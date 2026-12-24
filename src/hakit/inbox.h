#pragma once

// Bounded queue between the MQTT client callback and the main loop (rule 4.9): the callback only
// copies, the loop parses and acts.
//
// A message that does not fit (queue full, topic or payload too long, chunks out of order) is
// rejected as a whole and counted; nothing is truncated. The payload is stored with its length
// and a terminating NUL, so a payload with an embedded NUL can be told apart
// (strlen(payload) != length) and refused by the parser.
//
// Not thread-safe: push and pop must run in the same task, or the port must hand over itself.

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace hakit {

template <size_t Capacity = 4, size_t MaxTopic = 96, size_t MaxPayload = 128>
class Inbox {
public:
    struct Message {
        char topic[MaxTopic + 1];
        char payload[MaxPayload + 1];
        size_t length;
    };

    // A whole message. False (and counted) if it does not fit.
    bool push(const char* topic, const uint8_t* payload, size_t length) {
        if (partial_) {                            // a whole message cannot arrive inside a chunked one
            partial_ = false;
            ++dropped_;
        }
        if (!accepts(topic, payload, length, length)) return false;
        Message& slot = slots_[(head_ + count_) % Capacity];
        strcpy(slot.topic, topic);
        if (length > 0) memcpy(slot.payload, payload, length);
        slot.payload[length] = '\0';
        slot.length = length;
        ++count_;
        return true;
    }

    // A message delivered in pieces (clients that hand out the payload as it arrives).
    // index: offset of this piece in the payload; total: the whole payload length.
    // The message becomes visible with its last piece. False: this piece was not taken.
    bool pushChunk(const char* topic, const uint8_t* payload, size_t length, size_t index, size_t total) {
        if (index == 0) {
            if (partial_) {
                partial_ = false;
                ++dropped_;
            }
            if (!accepts(topic, payload, length, total)) return false;
            if (length > total) {
                ++dropped_;
                return false;
            }
            Message& slot = slots_[(head_ + count_) % Capacity];
            strcpy(slot.topic, topic);
            slot.length = 0;
            partial_ = true;
            partialTotal_ = total;
        } else if (!partial_) {
            return false;                          // the rest of a message that was already rejected
        }

        Message& slot = slots_[(head_ + count_) % Capacity];
        const bool inOrder = topic != nullptr && strcmp(topic, slot.topic) == 0 && index == slot.length &&
                             (payload != nullptr || length == 0) && length <= partialTotal_ - slot.length &&
                             total == partialTotal_;
        if (!inOrder) {
            partial_ = false;
            ++dropped_;
            return false;
        }
        if (length > 0) memcpy(slot.payload + slot.length, payload, length);
        slot.length += length;
        if (slot.length == partialTotal_) {
            slot.payload[slot.length] = '\0';
            partial_ = false;
            ++count_;
        }
        return true;
    }

    bool pop(Message& out) {
        if (count_ == 0) return false;
        out = slots_[head_];
        head_ = (head_ + 1) % Capacity;
        --count_;
        return true;
    }

    // Empties the queue and forgets a half-received message. The dropped counter stays.
    void clear() {
        head_ = 0;
        count_ = 0;
        partial_ = false;
    }

    // Forgets a half-received message (the connection was lost). Not counted.
    void resetPartial() { partial_ = false; }

    size_t size() const { return count_; }

    // Messages rejected: full, too long, out of order.
    uint32_t dropped() const { return dropped_; }

private:
    bool accepts(const char* topic, const uint8_t* payload, size_t length, size_t total) {
        const bool ok = topic != nullptr && (payload != nullptr || length == 0) && count_ < Capacity &&
                        total <= MaxPayload && strlen(topic) <= MaxTopic;
        if (!ok) ++dropped_;
        return ok;
    }

    Message slots_[Capacity];
    size_t head_ = 0;
    size_t count_ = 0;
    size_t partialTotal_ = 0;
    uint32_t dropped_ = 0;
    bool partial_ = false;
};

}  // namespace hakit
