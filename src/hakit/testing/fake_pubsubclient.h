#pragma once

// FakeSocket and FakePubSubClient: the calls of PubSubClient3 3.3.2 that the kit and the projects
// use, talking to a FakeBroker, with fault injection.
//
// Differences from the real client that a test author must know:
//  - Time passes only through connectBlocksMs / writeBlocksMs (the FakeClock is advanced).
//  - There is no keep-alive. A dead link is noticed on the next loop() (linkDown) or when the
//    socket is stopped.
//  - FakeSocket::stop() closes the connection without MQTT DISCONNECT, so the broker publishes
//    the will at once. disconnect() is the clean way and does not count as a stop.

#include <stddef.h>
#include <stdint.h>

#include <functional>
#include <string>
#include <vector>

#include "fake_broker.h"
#include "fake_clock.h"

namespace hakit {
namespace testing {

struct FakeSocket {
    int stops = 0;
    size_t writable = 2920;                            // free send buffer (two TCP segments on ESP8266)
    std::function<void()> onStop;                      // set by the client fake that owns the connection

    void stop() {
        ++stops;
        if (onStop) onStop();
    }
    size_t availableForWrite() { return writable; }
};

class FakePubSubClient {
public:
    FakePubSubClient(FakeBroker& broker, FakeClock& clock, FakeSocket& socket)
        : broker_(broker), clock_(clock), socket_(socket) {
        socket_.onStop = [this]() { dropped(); };
    }
    ~FakePubSubClient() { socket_.onStop = nullptr; }  // the broker session stays half-open, like after a reset
    FakePubSubClient(const FakePubSubClient&) = delete;
    FakePubSubClient& operator=(const FakePubSubClient&) = delete;

    // --- Fault injection -----------------------------------------------------------------------
    uint32_t connectBlocksMs = 0;      // clock advance per connect() (2000 with a dead host)
    uint32_t writeBlocksMs = 0;        // clock advance per publish()/write() (a full send buffer)
    int failWriteAfterBytes = -1;      // a streamed write returns short after this many payload bytes
    int failPublishes = 0;             // the next N publish() calls return false
    int failSubscribes = 0;            // the next N subscribe() calls return false
    bool linkDown = false;             // WiFi lost: all I/O fails, connected() turns false on the next loop()
    size_t bufferSize = 256;           // publish() fails when 7 + topic + payload exceeds it

    // --- Observation ---------------------------------------------------------------------------
    int connectAttempts = 0;
    std::vector<uint32_t> connectTimes;                // clock value at the start of every connect()
    std::string host;
    uint16_t port = 0;
    uint16_t socketTimeoutS = 15;                      // the real defaults
    uint16_t keepAliveS = 15;
    std::string lastClientId;
    std::string lastUser;
    std::string lastPassword;
    int session() const { return session_; }           // for broker.disconnect(session, false) in power-loss tests

    // --- The PubSubClient3 3.3.2 surface -------------------------------------------------------
    FakePubSubClient& setServer(const char* hostName, uint16_t portNumber) {
        host = hostName == nullptr ? "" : hostName;
        port = portNumber;
        return *this;
    }
    FakePubSubClient& setCallback(std::function<void(char*, uint8_t*, size_t)> callback) {
        callback_ = callback;
        return *this;
    }
    FakePubSubClient& setSocketTimeout(uint16_t seconds) {
        socketTimeoutS = seconds;
        return *this;
    }
    FakePubSubClient& setKeepAlive(uint16_t seconds) {
        keepAliveS = seconds;
        return *this;
    }
    bool setBufferSize(size_t size) {
        if (size == 0) return false;
        bufferSize = size;
        return true;
    }
    size_t getBufferSize() const { return bufferSize; }

    bool connect(const char* id, const char* user, const char* pass) {
        return connect(id, user, pass, nullptr, 0, false, nullptr);
    }

    bool connect(const char* id, const char* user, const char* pass,
                 const char* willTopic, uint8_t willQos, bool willRetain, const char* willMessage) {
        (void)willQos;
        ++connectAttempts;
        connectTimes.push_back(clock_.now());
        clock_.advance(connectBlocksMs);
        if (connected()) return false;                 // like the real client
        lastClientId = id == nullptr ? "" : id;
        lastUser = user == nullptr ? "" : user;
        lastPassword = pass == nullptr ? "" : pass;
        streaming_ = false;
        if (linkDown) {
            state_ = kConnectFailed;
            return false;
        }
        Will will;
        const bool hasWill = willTopic != nullptr;
        if (hasWill) will = Will{willTopic, willMessage == nullptr ? "" : willMessage, willRetain};
        session_ = broker_.connect(lastClientId, hasWill ? &will : nullptr);
        state_ = session_ >= 0 ? kConnected : kConnectFailed;
        return session_ >= 0;
    }

    // Clean DISCONNECT: no will.
    void disconnect() {
        if (session_ >= 0 && !linkDown) broker_.disconnect(session_, true);
        session_ = -1;
        streaming_ = false;
        state_ = kDisconnected;
    }

    bool connected() {
        if (session_ >= 0 && !broker_.alive(session_)) {
            session_ = -1;
            state_ = kConnectionLost;
        }
        return session_ >= 0;
    }

    // Delivers one queued message per call, like the real client.
    bool loop() {
        if (session_ >= 0 && linkDown) {
            session_ = -1;                             // the broker is not told: it has no keep-alive
            streaming_ = false;
            state_ = kConnectionLost;
        }
        if (!connected()) return false;
        Message m;
        if (broker_.pollDelivery(session_, m) && callback_) {
            std::vector<char> topic(m.topic.begin(), m.topic.end());
            topic.push_back('\0');
            std::vector<uint8_t> payload(m.payload.begin(), m.payload.end());
            payload.push_back(0);                      // room behind the payload, as in the real buffer
            callback_(topic.data(), payload.data(), m.payload.size());
        }
        return true;
    }

    bool publish(const char* topic, const char* payload) { return publish(topic, payload, false); }

    bool publish(const char* topic, const char* payload, bool retained) {
        const std::string text = payload == nullptr ? "" : payload;
        return publish(topic, reinterpret_cast<const uint8_t*>(text.data()), text.size(), retained);
    }

    bool publish(const char* topic, const uint8_t* payload, size_t length, bool retained) {
        clock_.advance(writeBlocksMs);
        if (!usable()) return false;
        breakStream();
        if (failPublishes > 0) {
            --failPublishes;
            return false;
        }
        const std::string t = topic == nullptr ? "" : topic;
        if (7 + t.size() + length > bufferSize) return false;
        return broker_.publish(session_, Message{t, std::string(reinterpret_cast<const char*>(payload), length), retained});
    }

    // Streaming is not limited by the buffer.
    bool beginPublish(const char* topic, size_t length, bool retained) {
        if (!usable()) return false;
        breakStream();
        streaming_ = true;
        streamTopic_ = topic == nullptr ? "" : topic;
        streamRetained_ = retained;
        streamAnnounced_ = length;
        streamPayload_.clear();
        return true;
    }

    size_t write(const uint8_t* data, size_t length) {
        clock_.advance(writeBlocksMs);
        if (!usable() || !streaming_) return 0;
        size_t accepted = length;
        if (failWriteAfterBytes >= 0) {
            const size_t limit = static_cast<size_t>(failWriteAfterBytes);
            const size_t room = streamPayload_.size() >= limit ? 0 : limit - streamPayload_.size();
            if (accepted > room) accepted = room;
        }
        streamPayload_.append(reinterpret_cast<const char*>(data), accepted);
        return accepted;
    }

    size_t write(uint8_t byte) { return write(&byte, 1); }

    // Like the real client it cannot know whether the announced length was honoured: a wrong
    // length is a protocol violation at the broker and the message is lost.
    bool endPublish() {
        if (!usable() || !streaming_) return false;
        streaming_ = false;
        if (streamPayload_.size() != streamAnnounced_) {
            ++broker_.violations;
            return true;
        }
        return broker_.publish(session_, Message{streamTopic_, streamPayload_, streamRetained_});
    }

    bool subscribe(const char* topic) {
        if (!usable()) return false;
        breakStream();
        if (failSubscribes > 0) {
            --failSubscribes;
            return false;
        }
        return broker_.subscribe(session_, topic == nullptr ? "" : topic);
    }

    // 0 connected, -1 disconnected, -2 connect failed, -3 connection lost (the real values).
    int state() {
        connected();
        return state_;
    }

private:
    enum : int { kConnected = 0, kDisconnected = -1, kConnectFailed = -2, kConnectionLost = -3 };

    bool usable() { return !linkDown && connected(); }

    // Another packet in the middle of a streamed publish corrupts the stream at the broker.
    void breakStream() {
        if (streaming_) {
            streaming_ = false;
            ++broker_.violations;
        }
    }

    // The socket was closed under the client: the broker sees a dead connection, publishes the will
    // and throws away a half-received packet.
    void dropped() {
        streaming_ = false;
        if (session_ < 0) return;
        if (!linkDown) broker_.disconnect(session_, false);
        session_ = -1;
        state_ = kConnectionLost;
    }

    FakeBroker& broker_;
    FakeClock& clock_;
    FakeSocket& socket_;
    std::function<void(char*, uint8_t*, size_t)> callback_;
    int session_ = -1;
    int state_ = kDisconnected;
    bool streaming_ = false;
    bool streamRetained_ = false;
    size_t streamAnnounced_ = 0;
    std::string streamTopic_;
    std::string streamPayload_;
};

}  // namespace testing
}  // namespace hakit
