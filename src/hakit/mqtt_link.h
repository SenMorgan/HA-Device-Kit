#pragma once

// MqttLink: the connection manager of a class M device. It owns the reconnect pause, the fixed
// announce sequence and the hand-over of received commands; the project reacts to four events.
//
// Announce sequence after every connect (rules 5.2, 6, 7.1):
//   1. connect with the last will ("offline", retained, QoS 1)
//   2. publish an empty retained message to every clearOnConnect topic (a stale non-idempotent
//      command must never be replayed)
//   3. subscribe to every filter, then to homeassistant/status
//   4. stream the discovery payload (retained)
//   5. publish "online" (retained)
//   6. emit Connected
// Any failed step closes the socket (the will says "offline") and the attempt is repeated after
// the pause of ReconnectPolicy: 5, 10, 20, 40, 60 s.
//
// What the project does on each event:
//   Connected     publish every retained <name>/state
//   StatesDue     publish the JSON state document unconditionally (10 s after the discovery,
//                 0-5 s after Home Assistant's "online")
//   Command       parse command(), record the intent, publish the resulting <name>/state
//   Disconnected  nothing mandatory
//
// Not thread-safe: onMessage*, poll, goOffline and the publish functions run in one task, from loop()
// or setup(). Never from a Ticker, a timer callback, an asynchronous web handler or an interrupt.

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <type_traits>

#include "discovery.h"
#include "discovery_schedule.h"
#include "inbox.h"
#include "json_state.h"
#include "mqtt_port.h"
#include "reconnect_policy.h"

namespace hakit {

struct LinkConfig {
    ConnectOptions connect;                            // willTopic = HA_TOPIC_AVAILABILITY, willPayload = "offline"
    const char* const* subscriptions = nullptr;        // e.g. { HA_SUB_COMMANDS, HA_TOPIC_COVER_POSITION_SET }; may be empty
    uint8_t subscriptionCount = 0;
    const char* const* clearOnConnect = nullptr;       // non-idempotent command topics, rule 5.2; may be empty
    uint8_t clearCount = 0;
    const DiscoverySource* discovery = nullptr;        // must outlive the link; nullptr = no discovery
    uint32_t (*random)(uint32_t limit) = nullptr;      // returns [0, limit); nullptr = no jitter
    uint32_t connectTimeoutMs = 10000;                 // for non-blocking ports
};

enum class LinkEvent : uint8_t { None, Connected, Disconnected, Command, StatesDue };

template <class Port, class InboxT = Inbox<>>
class MqttLink {
public:
    // config (and everything it points to) must outlive the link. It is read when it is used, so
    // it may be filled after the construction, but before the first poll().
    MqttLink(Port& port, const LinkConfig& config) : port_(port), config_(config) {
        checkPort();
    }
    // The link keeps a reference: a temporary config would dangle, so it does not compile.
    MqttLink(Port& port, const LinkConfig&& config) = delete;

    // From the client callback. Only copies; "homeassistant/status" is consumed here.
    void onMessage(const char* topic, const uint8_t* payload, size_t length) {
        if (isHaStatus(topic)) {
            if (length == 6 && payload != nullptr && memcmp(payload, "online", 6) == 0) haOnline_ = true;
            return;
        }
        inbox_.push(topic, payload, length);
    }

    // For clients that deliver a payload in pieces. index: offset of this piece; total: payload length.
    void onMessageChunk(const char* topic, const uint8_t* payload, size_t length, size_t index, size_t total) {
        if (isHaStatus(topic)) {
            if (index == 0 && length == total) onMessage(topic, payload, length);
            return;
        }
        inbox_.pushChunk(topic, payload, length, index, total);
    }

    // Call once per loop(). Returns at most one event per call, in the order
    // Disconnected, Connected, Command, StatesDue.
    // networkUp: WiFi has an address; false drops the connection (Disconnected, the queued
    // commands are discarded, then the usual reconnect pause). mayBlock: false while an actuator moves or local controls
    // must stay responsive; then no connect and no announce is started (rule 9.1).
    // Do not ignore the result: a Command event is delivered once.
    [[nodiscard]] LinkEvent poll(uint32_t now, bool networkUp, bool mayBlock) {
        if (failPending_) {                        // a blocking attempt failed: its pause starts now
            failPending_ = false;
            policy_.failed(now);
        }

        if (state_ == State::Connected) {
            if (networkUp) port_.loop();
            else port_.abort();                    // nothing received before the loss may run after it
            if (!networkUp || port_.state() != PortState::Connected) {
                state_ = State::Idle;
                schedule_.reset();
                inbox_.clear();                    // a command from before the loss is stale by the time we are back
                haOnline_ = false;
                policy_.failed(now);
                return LinkEvent::Disconnected;
            }
        } else if (state_ == State::Connecting) {
            port_.loop();
            const PortState portState = port_.state();
            if (portState == PortState::Connected) {
                if (mayBlock && announce(now)) return LinkEvent::Connected;
            } else if (portState == PortState::Disconnected || now - connectStartedAt_ >= config_.connectTimeoutMs) {
                port_.abort();
                state_ = State::Idle;
                policy_.failed(now);
            }
        } else if (state_ == State::Idle && networkUp && mayBlock && policy_.due(now)) {
            port_.startConnect(config_.connect);
            if (!Port::kBlockingConnect) {
                state_ = State::Connecting;
                connectStartedAt_ = now;
            } else if (port_.state() != PortState::Connected) {
                failPending_ = true;
            } else if (announce(now)) {
                return LinkEvent::Connected;
            }
        }

        if (state_ != State::Connected) return LinkEvent::None;
        if (haOnline_) {
            haOnline_ = false;
            schedule_.onHaOnline(now, config_.random != nullptr ? config_.random(DiscoverySchedule::kHaOnlineJitterMs) : 0);
        }
        if (inbox_.pop(command_)) return LinkEvent::Command;
        if (schedule_.statesDue(now)) return LinkEvent::StatesDue;
        return LinkEvent::None;
    }

    // Valid after LinkEvent::Command, until the next poll().
    const typename InboxT::Message& command() const { return command_; }

    bool connected() const { return state_ == State::Connected; }

    // QoS 0. False when not connected or when the client refused the packet.
    [[nodiscard]] bool publish(const char* topic, const char* payload, bool retain = false) {
        return publish(topic, reinterpret_cast<const uint8_t*>(payload), payload == nullptr ? 0 : strlen(payload), retain);
    }
    // publish(topic, text, length) does not compile: the length would be taken for "retain".
    template <class T, typename std::enable_if<!std::is_same<T, bool>::value, int>::type = 0>
    bool publish(const char* topic, const char* payload, T notABool) = delete;
    [[nodiscard]] bool publish(const char* topic, const uint8_t* payload, size_t length, bool retain) {
        return state_ == State::Connected && port_.publish(topic, payload, length, retain);
    }

    // To connect.clientId + "/state", QoS 0, not retained. False if the document is not complete
    // (state.finish() was not called or did not fit) or the write failed.
    [[nodiscard]] bool publishState(const JsonState& state) {
        char topic[kStateTopicSize];
        return state.ok() && stateTopic(topic) &&
               publish(topic, reinterpret_cast<const uint8_t*>(state.c_str()), state.length(), false);
    }

    // The same, but only when the port can take the packet without waiting (Port::canPublishNow).
    // False without sending anything otherwise: use these while an actuator moves and try again later.
    [[nodiscard]] bool publishIfIdle(const char* topic, const char* payload, bool retain = false) {
        return publishIfIdle(topic, reinterpret_cast<const uint8_t*>(payload), payload == nullptr ? 0 : strlen(payload), retain);
    }
    template <class T, typename std::enable_if<!std::is_same<T, bool>::value, int>::type = 0>
    bool publishIfIdle(const char* topic, const char* payload, T notABool) = delete;       // see publish
    [[nodiscard]] bool publishIfIdle(const char* topic, const uint8_t* payload, size_t length, bool retain) {
        return state_ == State::Connected && port_.canPublishNow(publishPacketSize(topic, length)) &&
               port_.publish(topic, payload, length, retain);
    }
    [[nodiscard]] bool publishStateIfIdle(const JsonState& state) {
        char topic[kStateTopicSize];
        return state.ok() && stateTopic(topic) &&
               publishIfIdle(topic, reinterpret_cast<const uint8_t*>(state.c_str()), state.length(), false);
    }

    // "offline" retained + clean disconnect; stays down until resume() (before a restart or an
    // OTA update, rule 7.1). No Disconnected event follows: the caller asked for it.
    void goOffline() {
        if (state_ == State::Connected) {
            if (config_.connect.willTopic != nullptr) {
                port_.publish(config_.connect.willTopic, reinterpret_cast<const uint8_t*>(kOffline), sizeof kOffline - 1, true);
            }
            port_.disconnect();
        } else if (state_ == State::Connecting) {
            port_.abort();
        }
        state_ = State::Stopped;
        failPending_ = false;
        haOnline_ = false;
        schedule_.reset();
        inbox_.clear();
    }

    // Allow connecting again after goOffline(); the first attempt is made at once.
    void resume() {
        if (state_ != State::Stopped) return;
        state_ = State::Idle;
        policy_.succeeded();
    }

    // Commands rejected by the inbox since boot (full, too long, chunks out of order).
    uint32_t droppedCommands() const { return inbox_.dropped(); }

private:
    static constexpr size_t kStateTopicSize = 48;      // slug (at most 40 characters) + "/state"

    // connect.clientId + "/state". False without a client id, or when it is too long.
    bool stateTopic(char (&topic)[kStateTopicSize]) const {
        const char* id = config_.connect.clientId;
        if (id == nullptr || strlen(id) + sizeof kStateSuffix > sizeof topic) return false;
        strcpy(topic, id);
        strcat(topic, kStateSuffix);
        return true;
    }

    enum class State : uint8_t { Stopped, Idle, Connecting, Announcing, Connected };

    static constexpr char kStateSuffix[] = "/state";
    static constexpr char kOnline[] = "online";
    static constexpr char kOffline[] = "offline";
    static constexpr char kHaStatus[] = "homeassistant/status";

    static bool isHaStatus(const char* topic) { return topic != nullptr && strcmp(topic, kHaStatus) == 0; }

    // The port concept of mqtt_port.h: a missing member fails here, naming it.
    static void checkPort() {
        static_assert(sizeof(static_cast<bool>(Port::kBlockingConnect)) > 0, "Port needs kBlockingConnect");
        static_assert(sizeof((static_cast<Port*>(nullptr)->startConnect(ConnectOptions()), 0)) > 0, "Port needs startConnect");
        static_assert(sizeof(static_cast<Port*>(nullptr)->state() == PortState::Connected) > 0, "Port needs state");
        static_assert(sizeof((static_cast<Port*>(nullptr)->loop(), 0)) > 0, "Port needs loop");
        static_assert(sizeof(static_cast<bool>(static_cast<Port*>(nullptr)->publish("", static_cast<const uint8_t*>(nullptr), size_t(0), false))) > 0,
                      "Port needs publish");
        static_assert(sizeof(static_cast<bool>(static_cast<Port*>(nullptr)->subscribe(""))) > 0, "Port needs subscribe");
        static_assert(sizeof(static_cast<bool>(static_cast<Port*>(nullptr)->publishDiscovery(*static_cast<const DiscoverySource*>(nullptr)))) > 0,
                      "Port needs publishDiscovery");
        static_assert(sizeof(static_cast<bool>(static_cast<Port*>(nullptr)->canPublishNow(size_t(0)))) > 0, "Port needs canPublishNow");
        static_assert(sizeof((static_cast<Port*>(nullptr)->abort(), 0)) > 0, "Port needs abort");
        static_assert(sizeof((static_cast<Port*>(nullptr)->disconnect(), 0)) > 0, "Port needs disconnect");
    }

    // Steps 2-5 of the sequence. On failure the socket is closed and the pause starts.
    bool announce(uint32_t now) {
        state_ = State::Announcing;
        inbox_.clear();                            // nothing received on an earlier connection is carried out now
        bool ok = true;
        for (uint8_t i = 0; ok && i < config_.clearCount; ++i) ok = port_.publish(config_.clearOnConnect[i], nullptr, 0, true);
        for (uint8_t i = 0; ok && i < config_.subscriptionCount; ++i) ok = port_.subscribe(config_.subscriptions[i]);
        ok = ok && port_.subscribe(kHaStatus);
        if (ok && config_.discovery != nullptr) ok = port_.publishDiscovery(*config_.discovery);
        if (ok && config_.connect.willTopic != nullptr) {
            ok = port_.publish(config_.connect.willTopic, reinterpret_cast<const uint8_t*>(kOnline), sizeof kOnline - 1, true);
        }
        if (!ok) {
            if (port_.state() != PortState::Disconnected) port_.abort();   // publishDiscovery has closed it already
            state_ = State::Idle;
            if (Port::kBlockingConnect) failPending_ = true; else policy_.failed(now);
            return false;
        }
        state_ = State::Connected;
        policy_.succeeded();
        haOnline_ = false;
        schedule_.onDiscoveryPublished(now);
        return true;
    }

    Port& port_;
    const LinkConfig& config_;
    InboxT inbox_;
    typename InboxT::Message command_ = {};
    ReconnectPolicy policy_;
    DiscoverySchedule schedule_;
    uint32_t connectStartedAt_ = 0;
    State state_ = State::Idle;
    bool failPending_ = false;
    bool haOnline_ = false;
};

template <class Port, class InboxT> constexpr char MqttLink<Port, InboxT>::kStateSuffix[];
template <class Port, class InboxT> constexpr char MqttLink<Port, InboxT>::kOnline[];
template <class Port, class InboxT> constexpr char MqttLink<Port, InboxT>::kOffline[];
template <class Port, class InboxT> constexpr char MqttLink<Port, InboxT>::kHaStatus[];

}  // namespace hakit
