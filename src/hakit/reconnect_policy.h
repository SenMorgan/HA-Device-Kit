#pragma once

// Growing pause between connection attempts: 5, 10, 20, 40, 60, 60 ... seconds (rule 9.2).
// The pause counts from the END of a failed attempt, so a blocking attempt does not eat it.

#include <stdint.h>

namespace hakit {

class ReconnectPolicy {
public:
    explicit ReconnectPolicy(uint32_t minMs = 5000, uint32_t maxMs = 60000)
        : minMs_(minMs), maxMs_(maxMs < minMs ? minMs : maxMs), delayMs_(minMs) {}

    // True before the first attempt and after succeeded(); otherwise once the pause is over.
    // Call it regularly (every loop): the comparison is by subtraction and must be evaluated
    // at least once within 49 days of the failure.
    bool due(uint32_t now) const { return !waiting_ || now - failedAt_ >= delayMs_; }

    // Call at the end of the attempt. The first failure waits minMs, each further one twice the
    // previous pause, up to maxMs.
    void failed(uint32_t now) {
        if (waiting_) {
            delayMs_ = delayMs_ >= maxMs_ / 2 ? maxMs_ : delayMs_ * 2;
            if (delayMs_ > maxMs_) delayMs_ = maxMs_;
        } else {
            delayMs_ = minMs_;
        }
        waiting_ = true;
        failedAt_ = now;
    }

    // The pause returns to minMs and nothing is pending.
    void succeeded() {
        waiting_ = false;
        delayMs_ = minMs_;
    }

    // The pause that applies now (after the last failed()), or minMs.
    uint32_t delayMs() const { return delayMs_; }

private:
    uint32_t minMs_;
    uint32_t maxMs_;
    uint32_t delayMs_;
    uint32_t failedAt_ = 0;
    bool waiting_ = false;
};

}  // namespace hakit
