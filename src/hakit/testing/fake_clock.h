#pragma once

// A clock the test moves by hand. Time is uint32_t milliseconds and wraps like millis().

#include <stdint.h>

namespace hakit {
namespace testing {

struct FakeClock {
    uint32_t ms = 0;
    uint32_t now() const { return ms; }
    void advance(uint32_t deltaMs) { ms += deltaMs; }
    void set(uint32_t value) { ms = value; }           // e.g. 0xFFFFF000 for rollover tests
};

}  // namespace testing
}  // namespace hakit
