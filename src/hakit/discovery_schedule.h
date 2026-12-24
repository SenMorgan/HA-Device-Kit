#pragma once

// When to publish states after a discovery message (rule 6):
//  - class M: 10 s after the discovery, and 0-5 s (random) after Home Assistant reports "online";
//  - classes B and E: whether the discovery must be published at all on this wake-up.

#include <stdint.h>

namespace hakit {

class DiscoverySchedule {
public:
    static constexpr uint32_t kStatesDelayMs = 10000;
    static constexpr uint32_t kHaOnlineJitterMs = 5000;

    // States are due kStatesDelayMs later.
    void onDiscoveryPublished(uint32_t now) { arm(now, kStatesDelayMs); }

    // States are due jitterMs later (limited to below kHaOnlineJitterMs). A wait that is already
    // running is never shortened: Home Assistant still needs the time after the discovery.
    void onHaOnline(uint32_t now, uint32_t jitterMs) {
        if (jitterMs >= kHaOnlineJitterMs) jitterMs = kHaOnlineJitterMs - 1;
        if (armed_) {
            const uint32_t elapsed = now - armedAt_;
            const uint32_t remaining = elapsed >= delayMs_ ? 0 : delayMs_ - elapsed;
            if (remaining > jitterMs) jitterMs = remaining;
        }
        arm(now, jitterMs);
    }

    // True once per arming.
    bool statesDue(uint32_t now) {
        if (!armed_ || now - armedAt_ < delayMs_) return false;
        armed_ = false;
        return true;
    }

    void reset() { armed_ = false; }

private:
    void arm(uint32_t now, uint32_t delayMs) {
        armed_ = true;
        armedAt_ = now;
        delayMs_ = delayMs;
    }

    uint32_t armedAt_ = 0;
    uint32_t delayMs_ = 0;
    bool armed_ = false;
};

// Classes B and E: publish discovery when this returns true, store the CRC only after success.
// rtcValid: the stored CRC and the time counter survived (not a cold boot).
inline bool discoveryNeeded(bool rtcValid, uint32_t storedCrc, uint32_t currentCrc,
                            uint32_t secondsSincePublish, uint32_t refreshSeconds = 86400) {
    return !rtcValid || storedCrc != currentCrc || secondsSincePublish >= refreshSeconds;
}

}  // namespace hakit
