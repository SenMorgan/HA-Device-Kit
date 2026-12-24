#pragma once

// An in-memory MQTT broker for host tests: retained messages, wildcard subscriptions, wills,
// session take-over. Delivery is pull-based (pollDelivery), so a test decides when a client
// "receives".
//
// Limits (see docs/EXPERIMENTS.md, "What the fakes do not model"):
//  - no keep-alive: a client that silently disappears is noticed only when the test calls
//    disconnect(session, false) or when the same client id connects again;
//  - no QoS above 0 for deliveries, no persistent sessions, no authentication, no ACL.

#include <stddef.h>

#include <deque>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace hakit {
namespace testing {

struct Message {
    std::string topic;
    std::string payload;
    bool retained;
};

struct Will {
    std::string topic;
    std::string payload;
    bool retain;
};

// MQTT 3.1.1 section 4.7: '+' is one level (also an empty one), '#' is the rest including the
// parent level; a wildcard at the first level does not match a topic that starts with '$'.
inline bool topicMatches(const std::string& filter, const std::string& topic) {
    if (!topic.empty() && topic[0] == '$' && !filter.empty() && (filter[0] == '+' || filter[0] == '#')) return false;
    size_t f = 0, t = 0;
    while (true) {
        const size_t fEnd = filter.find('/', f);
        const std::string level = filter.substr(f, fEnd == std::string::npos ? std::string::npos : fEnd - f);
        if (level == "#") return true;
        if (t == std::string::npos) return false;      // the topic has no more levels
        const size_t tEnd = topic.find('/', t);
        if (level != "+" && level != topic.substr(t, tEnd == std::string::npos ? std::string::npos : tEnd - t)) return false;
        const bool filterDone = fEnd == std::string::npos;
        const bool topicDone = tEnd == std::string::npos;
        if (filterDone) return topicDone;
        f = fEnd + 1;
        t = topicDone ? std::string::npos : tEnd + 1;
    }
}

class FakeBroker {
public:
    bool up = true;                                    // false: every connect fails
    std::vector<Message> log;                          // every PUBLISH received from a device client, in order,
                                                       // and every will the broker published for one
    // Access rules: return true to throw a client's publish away. The client is not told (QoS 0
    // has no answer), exactly like a broker ACL that denies the write.
    std::function<bool(const std::string& clientId, const Message& message)> denyPublish;
    int denied = 0;                                    // publishes swallowed by denyPublish
    int violations = 0;                                // announced length != bytes received

    // --- Test side -------------------------------------------------------------------------

    // Pre-seeds a retained message, e.g. a stale "OPEN". Not logged, not delivered to live sessions.
    void setRetained(const std::string& topic, const std::string& payload) {
        if (payload.empty()) retained_.erase(topic); else retained_[topic] = payload;
    }

    const std::string* retained(const std::string& topic) const {      // nullptr = none
        const auto it = retained_.find(topic);
        return it == retained_.end() ? nullptr : &it->second;
    }

    // A publish from another client (Home Assistant). Not logged.
    void publishFrom(const std::string& topic, const std::string& payload, bool retain = false) {
        route(Message{topic, payload, retain});
    }

    // All sessions dropped, no wills (the broker process died).
    void restart(bool keepRetained) {
        for (Session& s : sessions_) {
            s.alive = false;
            s.queue.clear();
        }
        if (!keepRetained) retained_.clear();
    }

    size_t count(const std::string& topic) const {
        size_t n = 0;
        for (const Message& m : log) n += m.topic == topic ? 1 : 0;
        return n;
    }

    const Message* last(const std::string& topic) const {
        for (size_t i = log.size(); i > 0; --i) {
            if (log[i - 1].topic == topic) return &log[i - 1];
        }
        return nullptr;
    }

    bool has(const std::string& topic, const std::string& payload) const {
        for (const Message& m : log) {
            if (m.topic == topic && m.payload == payload) return true;
        }
        return false;
    }

    void clearLog() { log.clear(); }

    // The live session of a client id, or -1.
    int sessionOf(const std::string& clientId) const {
        for (size_t i = 0; i < sessions_.size(); ++i) {
            if (sessions_[i].alive && sessions_[i].clientId == clientId) return static_cast<int>(i);
        }
        return -1;
    }

    // The will a session registered, or nullptr.
    const Will* willOf(int session) const {
        return valid(session) && sessions_[static_cast<size_t>(session)].hasWill
                   ? &sessions_[static_cast<size_t>(session)].will : nullptr;
    }

    // --- Used by client fakes ----------------------------------------------------------------

    // -1 when down. The same clientId takes over: the old session is closed and its will published.
    int connect(const std::string& clientId, const Will* will) {
        if (!up) return -1;
        const int old = sessionOf(clientId);
        if (old >= 0) disconnect(old, false);
        Session s;
        s.clientId = clientId;
        s.hasWill = will != nullptr;
        if (will != nullptr) s.will = *will;
        sessions_.push_back(s);
        return static_cast<int>(sessions_.size() - 1);
    }

    // Unclean: the will is published.
    void disconnect(int session, bool clean) {
        if (!alive(session)) return;
        Session& s = sessions_[static_cast<size_t>(session)];
        s.alive = false;
        s.queue.clear();
        if (!clean && s.hasWill) {
            const Message m{s.will.topic, s.will.payload, s.will.retain};
            log.push_back(m);
            route(m);
        }
    }

    bool alive(int session) const { return valid(session) && sessions_[static_cast<size_t>(session)].alive; }

    // Matching retained messages are queued first, flagged retained.
    bool subscribe(int session, const std::string& filter) {
        if (!alive(session)) return false;
        Session& s = sessions_[static_cast<size_t>(session)];
        s.filters.push_back(filter);
        for (const auto& entry : retained_) {
            if (topicMatches(filter, entry.first)) s.queue.push_back(Message{entry.first, entry.second, true});
        }
        return true;
    }

    // An empty retained payload deletes the retained message.
    bool publish(int session, const Message& message) {
        if (!alive(session)) return false;
        if (denyPublish && denyPublish(sessions_[static_cast<size_t>(session)].clientId, message)) {
            ++denied;
            return true;
        }
        log.push_back(message);
        route(message);
        return true;
    }

    // FIFO; retained replays precede later publishes.
    bool pollDelivery(int session, Message& out) {
        if (!alive(session)) return false;
        Session& s = sessions_[static_cast<size_t>(session)];
        if (s.queue.empty()) return false;
        out = s.queue.front();
        s.queue.pop_front();
        return true;
    }

private:
    struct Session {
        std::string clientId;
        bool alive = true;
        bool hasWill = false;
        Will will;
        std::vector<std::string> filters;
        std::deque<Message> queue;
    };

    bool valid(int session) const { return session >= 0 && static_cast<size_t>(session) < sessions_.size(); }

    // Stores the retained copy and hands the message to every live subscriber. A live delivery
    // never carries the retain flag (MQTT 3.1.1, 3.3.1.3).
    void route(const Message& message) {
        if (message.retained) setRetained(message.topic, message.payload);
        for (Session& s : sessions_) {
            if (!s.alive) continue;
            for (const std::string& filter : s.filters) {
                if (topicMatches(filter, message.topic)) {
                    s.queue.push_back(Message{message.topic, message.payload, false});
                    break;
                }
            }
        }
    }

    std::map<std::string, std::string> retained_;
    std::vector<Session> sessions_;
};

}  // namespace testing
}  // namespace hakit
