#pragma once

// Storage port for settings and reset-surviving state (rule 9.5).
// A storage has one slot (RTC memory) or two (flash, so that one valid copy always survives a
// power cut during a write).

#include <stddef.h>
#include <stdint.h>

namespace hakit {

class Storage {
public:
    virtual ~Storage() = default;
    virtual uint8_t slots() const = 0;                 // 1 (RTC memory) or 2 (flash)
    virtual size_t capacity() const = 0;               // bytes per slot
    // Reads length bytes from the start of the slot. False: bad slot, length > capacity, read error.
    virtual bool read(uint8_t slot, uint8_t* out, size_t length) = 0;
    // Replaces the whole slot; bytes after length are unspecified. False: nothing may be assumed
    // about the slot's content.
    virtual bool write(uint8_t slot, const uint8_t* data, size_t length) = 0;
};

}  // namespace hakit
