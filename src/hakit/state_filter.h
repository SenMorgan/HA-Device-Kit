#pragma once

// Publish on change with a heartbeat, for the N numbers of the JSON state document (rule 7.6).
//
//   static const float kMinChange[3] = {0.2f, 1.0f, hakit::StateFilter<3>::kHeartbeatOnly};
//   hakit::StateFilter<3> filter(kMinChange);
//   const float values[3] = {temperature, humidity, uptime};
//   if (filter.isDue(values, now) && publish(...)) filter.markPublished(values, now);
//
// The reference is the last PUBLISHED value, so a slow drift is not lost and a failed publish is
// retried on the next call.

#include <math.h>
#include <stddef.h>
#include <stdint.h>

namespace hakit {

template <size_t N>
class StateFilter {
public:
    // A threshold for a value that never triggers by change (uptime).
    static constexpr float kHeartbeatOnly = INFINITY;

    explicit StateFilter(const float (&minChange)[N], uint32_t heartbeatMs = 300000) : heartbeatMs_(heartbeatMs) {
        for (size_t i = 0; i < N; ++i) {
            minChange_[i] = minChange[i];
            last_[i] = NAN;
        }
    }

    // True if never published, if any |value - lastPublished| >= minChange, if any value changed
    // between NaN and a number, or if heartbeatMs has passed since the last publish.
    // A minChange of zero or less means "any difference".
    bool isDue(const float (&values)[N], uint32_t now) const {
        if (!published_) return true;
        if (now - publishedAt_ >= heartbeatMs_) return true;
        for (size_t i = 0; i < N; ++i) {
            const bool wasNan = isnan(last_[i]);
            const bool isNan = isnan(values[i]);
            if (wasNan != isNan) return true;
            if (isNan) continue;
            if (minChange_[i] > 0.0f ? fabsf(values[i] - last_[i]) >= minChange_[i] : values[i] != last_[i]) return true;
        }
        return false;
    }

    // Only after a successful publish.
    void markPublished(const float (&values)[N], uint32_t now) {
        for (size_t i = 0; i < N; ++i) last_[i] = values[i];
        publishedAt_ = now;
        published_ = true;
    }

    // The next isDue() is true.
    void invalidate() { published_ = false; }

private:
    float minChange_[N];
    float last_[N];
    uint32_t heartbeatMs_;
    uint32_t publishedAt_ = 0;
    bool published_ = false;
};

template <size_t N>
constexpr float StateFilter<N>::kHeartbeatOnly;

}  // namespace hakit
