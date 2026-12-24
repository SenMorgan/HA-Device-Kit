#pragma once

// "Is the last reading still fresh?" A value is fresh from mark() until timeoutMs later and then
// stays stale until the next mark(), also across the millis() rollover.
//
//   hakit::FreshnessLatch pm25Fresh(30000);
//   if (frameParsed) pm25Fresh.mark(now);
//   state.num("pm25", pm25Fresh.isFresh(now) ? pm25 : NAN, 0);
//
// isFresh() must be called at least once between the timeout and 49 days after the last mark()
// (any loop does): that call latches "stale", after which time no longer matters.

#include <stdint.h>

namespace hakit {

class FreshnessLatch {
public:
    explicit FreshnessLatch(uint32_t timeoutMs) : timeoutMs_(timeoutMs) {}

    // A good reading arrived.
    void mark(uint32_t now) {
        markedAt_ = now;
        fresh_ = true;
    }

    // False before the first mark() and from timeoutMs after the last one.
    bool isFresh(uint32_t now) {
        if (fresh_ && now - markedAt_ >= timeoutMs_) fresh_ = false;
        return fresh_;
    }

    // Back to "never marked".
    void reset() { fresh_ = false; }

    uint32_t timeoutMs() const { return timeoutMs_; }

private:
    uint32_t timeoutMs_;
    uint32_t markedAt_ = 0;
    bool fresh_ = false;
};

}  // namespace hakit
