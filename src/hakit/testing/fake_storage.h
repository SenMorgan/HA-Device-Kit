#pragma once

// FakeFlash and FakeRtc: hakit::Storage implementations with the failure modes of the real media.

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <vector>

#include "../persist.h"

namespace hakit {
namespace testing {

class FakeFlash : public hakit::Storage {
public:
    explicit FakeFlash(uint8_t slots = 2, size_t capacity = 4096)   // starts erased, all 0xFF
        : data_(slots, std::vector<uint8_t>(capacity, 0xFF)), capacity_(capacity) {}

    int writeCount = 0;                // every write attempt that touched the slot (wear budget assertions)
    int tearNextWriteAfter = -1;       // the next write erases the slot, programs only this many bytes, returns false
    bool failWrites = false;           // write() returns false, slot untouched

    uint8_t slots() const override { return static_cast<uint8_t>(data_.size()); }
    size_t capacity() const override { return capacity_; }

    bool read(uint8_t slot, uint8_t* out, size_t length) override {
        if (slot >= data_.size() || length > capacity_) return false;
        memcpy(out, data_[slot].data(), length);
        return true;
    }

    bool write(uint8_t slot, const uint8_t* data, size_t length) override {
        if (slot >= data_.size() || length > capacity_ || failWrites) return false;
        ++writeCount;
        erase(slot);                                   // a sector is erased before it is programmed
        size_t programmed = length;
        bool complete = true;
        if (tearNextWriteAfter >= 0) {                 // power is lost in the middle
            if (static_cast<size_t>(tearNextWriteAfter) < programmed) programmed = static_cast<size_t>(tearNextWriteAfter);
            tearNextWriteAfter = -1;
            complete = false;
        }
        memcpy(data_[slot].data(), data, programmed);
        return complete;
    }

    void corrupt(uint8_t slot, size_t offset) { data_.at(slot).at(offset) ^= 0x5A; }   // flips bits of one byte
    void erase(uint8_t slot) { data_.at(slot).assign(capacity_, 0xFF); }
    std::vector<uint8_t>& raw(uint8_t slot) { return data_.at(slot); }

private:
    std::vector<std::vector<uint8_t>> data_;
    size_t capacity_;
};

class FakeRtc : public hakit::Storage {                // one slot
public:
    // 384 bytes = blocks 32..127 of the ESP8266 RTC user memory. Starts with garbage, like after power-on.
    explicit FakeRtc(size_t capacity = 384) : data_(capacity) { scramble(); }

    int writeCount = 0;

    uint8_t slots() const override { return 1; }
    size_t capacity() const override { return data_.size(); }

    bool read(uint8_t slot, uint8_t* out, size_t length) override {
        if (slot != 0 || length > data_.size()) return false;
        memcpy(out, data_.data(), length);
        return true;
    }

    bool write(uint8_t slot, const uint8_t* data, size_t length) override {
        if (slot != 0 || length > data_.size()) return false;
        ++writeCount;
        memcpy(data_.data(), data, length);            // RAM: the bytes behind length keep their old value
        return true;
    }

    // Fills the memory with deterministic garbage; every call gives another pattern.
    void powerLoss() { scramble(); }
    std::vector<uint8_t>& raw() { return data_; }

private:
    void scramble() {
        uint32_t x = 0x9E3779B9u * ++generation_;      // xorshift32, never zero
        for (uint8_t& byte : data_) {
            x ^= x << 13;
            x ^= x >> 17;
            x ^= x << 5;
            byte = static_cast<uint8_t>(x >> 11);
        }
    }

    std::vector<uint8_t> data_;
    uint32_t generation_ = 0;
};

}  // namespace testing
}  // namespace hakit
