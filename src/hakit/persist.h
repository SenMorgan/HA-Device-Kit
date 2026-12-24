#pragma once

// Settings and reset-surviving state (rule 9.5): a Storage port and versioned, CRC-protected blobs.
//
//   struct Settings { uint32_t interval; int16_t offset; char label[8]; };
//   Settings s;
//   if (hakit::loadBlob(flash, 0x53455431, 1, s) != hakit::LoadResult::Ok) s = defaults();
//   ...
//   if (!hakit::saveBlob(flash, 0x53455431, 1, s)) { /* report, keep the value in RAM */ }
//
// Slot format, little-endian: magic u32, version u16, length u16, sequence u32, crc32 u32
// (CRC over the first 12 bytes and the payload), then the payload.
//
// A storage has one slot (RTC memory) or two (flash). With two slots a save goes to the slot that
// does not hold the newest valid copy, so a power cut during the write leaves the previous value
// readable. A save of identical bytes writes nothing (no flash wear on every boot).
//
// ONE STORAGE HOLDS ONE BLOB (one magic). Both slots belong to it: that is what makes a save
// atomic. A second kind of data needs a storage of its own (another flash region, another RTC
// offset; SafeModeCounter counts as a second kind). saveBlob refuses to write, and returns false,
// when a slot holds an intact blob of another magic. This check covers foreign blobs of up to
// 240 payload bytes; garbage, erased flash and a damaged foreign blob do not block saving.
// eraseStorage() frees such a storage for the new magic.
//
// The payload is the object's memory image: T must be trivially copyable, and its padding bytes
// are part of the image. Fill a struct with memset(&s, 0, sizeof s) before setting its fields,
// otherwise "identical" values may differ in their padding and be written again.

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "crc32.h"

// The largest type loadBlob and saveBlob accept. They hold a copy of it (plus 16 bytes, plus 256 for
// the check of another blob) on the stack, and the ESP8266 has 4 KB of stack in all. Raise it only as
// a build flag for the whole firmware, and only with the stack to spare.
#ifndef HAKIT_MAX_BLOB_BYTES
#define HAKIT_MAX_BLOB_BYTES 1024
#endif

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

// One slot over caller memory, e.g. an ESP32 RTC_NOINIT_ATTR array that survives a reset.
class BufferStorage : public Storage {
public:
    BufferStorage(uint8_t* buffer, size_t size) : buffer_(buffer), size_(buffer == nullptr ? 0 : size) {}

    uint8_t slots() const override { return 1; }
    size_t capacity() const override { return size_; }

    bool read(uint8_t slot, uint8_t* out, size_t length) override {
        if (slot != 0 || length > size_) return false;
        memcpy(out, buffer_, length);
        return true;
    }

    bool write(uint8_t slot, const uint8_t* data, size_t length) override {
        if (slot != 0 || length > size_) return false;
        memcpy(buffer_, data, length);
        return true;
    }

private:
    uint8_t* buffer_;
    size_t size_;
};

// Empty: no slot carries the magic. Corrupt: the magic is there but no slot passes the checks.
// VersionMismatch: a slot carries the magic with another version (its CRC is checked unless the
// stored payload is longer than 240 bytes and differs in length from T). The output is written
// only for Ok.
enum class LoadResult : uint8_t { Ok, Empty, Corrupt, VersionMismatch };

namespace detail {

constexpr size_t kBlobHeader = 16;

// The length field has 16 bits; HAKIT_MAX_BLOB_BYTES protects the stack.
constexpr bool blobSizeAllowed(size_t bytes) { return bytes <= HAKIT_MAX_BLOB_BYTES && bytes <= 0xFFFF; }

enum class SlotKind : uint8_t { Empty, Corrupt, Valid, OtherVersion, Foreign };

struct SlotInfo {
    SlotKind kind;
    uint32_t sequence;
};

inline uint32_t getLe32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 | static_cast<uint32_t>(p[2]) << 16 |
           static_cast<uint32_t>(p[3]) << 24;
}
inline uint16_t getLe16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | p[1] << 8); }
inline void putLe32(uint8_t* p, uint32_t v) {
    for (int i = 0; i < 4; ++i) p[i] = static_cast<uint8_t>(v >> (8 * i));
}
inline void putLe16(uint8_t* p, uint16_t v) {
    p[0] = static_cast<uint8_t>(v);
    p[1] = static_cast<uint8_t>(v >> 8);
}

inline uint32_t blobCrc(const uint8_t* image, size_t payloadLength) {
    uint32_t crc = crc32Update(0xFFFFFFFF, image, 12);
    return crc32Final(crc32Update(crc, image + kBlobHeader, payloadLength));
}

// A blob of another version usually has another length. Up to kVerifiableOtherLength bytes its CRC
// is checked (so a torn header is not mistaken for an old version); a longer one is accepted when
// it fits the slot.
constexpr size_t kVerifiableOtherLength = 240;

#if defined(__GNUC__)
__attribute__((noinline))
#endif
inline bool otherLengthIsPlausible(Storage& storage, uint8_t slot, size_t storedLength, uint32_t storedCrc) {
    if (kBlobHeader + storedLength > storage.capacity()) return false;
    if (storedLength > kVerifiableOtherLength) return true;
    uint8_t other[kBlobHeader + kVerifiableOtherLength];
    return storage.read(slot, other, kBlobHeader + storedLength) && blobCrc(other, storedLength) == storedCrc;
}

// Reads header and payload of one slot into image (kBlobHeader + payloadLength bytes) and judges it.
inline SlotInfo readSlot(Storage& storage, uint8_t slot, uint32_t magic, uint16_t version, uint8_t* image, size_t payloadLength) {
    SlotInfo info = {SlotKind::Corrupt, 0};
    if (!storage.read(slot, image, kBlobHeader + payloadLength)) return info;
    if (getLe32(image) != magic) {
        // An intact blob of another magic is somebody else's data, anything else is free space.
        const size_t storedLength = getLe16(image + 6);
        const bool foreign = storedLength <= kVerifiableOtherLength &&
                             otherLengthIsPlausible(storage, slot, storedLength, getLe32(image + 12));
        info.kind = foreign ? SlotKind::Foreign : SlotKind::Empty;
        return info;
    }
    info.sequence = getLe32(image + 8);
    const bool lengthFits = getLe16(image + 6) == payloadLength;
    const bool crcFits = lengthFits && getLe32(image + 12) == blobCrc(image, payloadLength);
    if (getLe16(image + 4) == version) {
        if (crcFits) info.kind = SlotKind::Valid;
    } else if (lengthFits) {
        if (crcFits) info.kind = SlotKind::OtherVersion;
    } else if (otherLengthIsPlausible(storage, slot, getLe16(image + 6), getLe32(image + 12))) {
        info.kind = SlotKind::OtherVersion;
    }
    return info;
}

// Sequence numbers wrap: a is newer than b when it is ahead by less than half the range.
inline bool newer(uint32_t a, uint32_t b) { return static_cast<int32_t>(a - b) > 0; }

}  // namespace detail

// Takes the valid slot with the highest sequence. T must be trivially copyable and
// sizeof(T) + 16 <= storage.capacity() (otherwise Empty), and at most HAKIT_MAX_BLOB_BYTES long. Uses
// sizeof(T) + 16 bytes of stack, and 256 more while it looks at a blob of another magic or length.
template <class T>
[[nodiscard]] LoadResult loadBlob(Storage& storage, uint32_t magic, uint16_t version, T& out) {
    static_assert(__is_trivially_copyable(T), "loadBlob needs a trivially copyable type");
    static_assert(detail::blobSizeAllowed(sizeof(T)), "loadBlob: the type is larger than HAKIT_MAX_BLOB_BYTES (it is copied to the stack)");
    if (detail::kBlobHeader + sizeof(T) > storage.capacity()) return LoadResult::Empty;

    uint8_t image[detail::kBlobHeader + sizeof(T)];
    bool found = false, sawMagic = false, sawOtherVersion = false;
    uint32_t bestSequence = 0;
    for (uint8_t slot = 0; slot < storage.slots(); ++slot) {
        const detail::SlotInfo info = detail::readSlot(storage, slot, magic, version, image, sizeof(T));
        sawMagic = sawMagic || (info.kind != detail::SlotKind::Empty && info.kind != detail::SlotKind::Foreign);
        sawOtherVersion = sawOtherVersion || info.kind == detail::SlotKind::OtherVersion;
        if (info.kind == detail::SlotKind::Valid && (!found || detail::newer(info.sequence, bestSequence))) {
            found = true;
            bestSequence = info.sequence;
            memcpy(&out, image + detail::kBlobHeader, sizeof(T));
        }
    }
    if (found) return LoadResult::Ok;
    if (sawOtherVersion) return LoadResult::VersionMismatch;
    return sawMagic ? LoadResult::Corrupt : LoadResult::Empty;
}

// Writes the slot that does not hold the newest valid copy, with sequence + 1. Writes nothing and
// returns true when the newest valid copy already holds identical bytes. A copy with another
// version is kept until a second save needs its slot. False: the write failed, T does not fit, or
// the storage holds a blob of another magic (see the top of this file); the previous value, if
// any, is still loadable.
template <class T>
[[nodiscard]] bool saveBlob(Storage& storage, uint32_t magic, uint16_t version, const T& value) {
    static_assert(__is_trivially_copyable(T), "saveBlob needs a trivially copyable type");
    static_assert(detail::blobSizeAllowed(sizeof(T)), "saveBlob: the type is larger than HAKIT_MAX_BLOB_BYTES (it is copied to the stack)");
    const uint8_t slots = storage.slots();
    if (slots == 0 || detail::kBlobHeader + sizeof(T) > storage.capacity()) return false;

    uint8_t image[detail::kBlobHeader + sizeof(T)];
    int newest = -1, spare = -1, oldestOther = -1;
    uint32_t newestSequence = 0, oldestOtherSequence = 0, highestSequence = 0;
    bool newestIdentical = false, anySequence = false;
    for (uint8_t slot = 0; slot < slots; ++slot) {
        const detail::SlotInfo info = detail::readSlot(storage, slot, magic, version, image, sizeof(T));
        if (info.kind == detail::SlotKind::Foreign) return false;      // not ours to overwrite
        if (info.kind == detail::SlotKind::Valid || info.kind == detail::SlotKind::OtherVersion) {
            if (!anySequence || detail::newer(info.sequence, highestSequence)) highestSequence = info.sequence;
            anySequence = true;
        }
        if (info.kind == detail::SlotKind::Valid) {
            if (newest < 0 || detail::newer(info.sequence, newestSequence)) {
                newest = slot;
                newestSequence = info.sequence;
                newestIdentical = memcmp(image + detail::kBlobHeader, &value, sizeof(T)) == 0;
            }
        } else if (info.kind == detail::SlotKind::OtherVersion) {
            if (oldestOther < 0 || detail::newer(oldestOtherSequence, info.sequence)) {
                oldestOther = slot;
                oldestOtherSequence = info.sequence;
            }
        } else if (spare < 0) {
            spare = slot;                              // empty or corrupt: nothing to lose
        }
    }
    if (newest >= 0 && newestIdentical) return true;

    int target;
    if (slots == 1) target = 0;
    else if (spare >= 0) target = spare;
    else if (oldestOther >= 0) target = oldestOther;
    else target = (newest + 1) % slots;

    detail::putLe32(image, magic);
    detail::putLe16(image + 4, version);
    detail::putLe16(image + 6, static_cast<uint16_t>(sizeof(T)));
    detail::putLe32(image + 8, anySequence ? highestSequence + 1 : 1);
    memcpy(image + detail::kBlobHeader, &value, sizeof(T));
    detail::putLe32(image + 12, detail::blobCrc(image, sizeof(T)));
    return storage.write(static_cast<uint8_t>(target), image, sizeof image);
}


// Invalidates every slot of the storage, whatever magic it holds, so that the next saveBlob
// succeeds. The way out when saveBlob refuses a foreign blob: after a changed magic, or after an
// update moved the RTC layout (RTC memory survives an OTA restart). saveBlob never does this itself.
//
// Call it only for storage the caller owns, and once:
//  - flash: in the firmware that changes the layout, when saveBlob returns false and loadBlob does
//    not return Ok;
//  - RTC memory (no wear): at boot, whenever loadBlob with the current magic and version does not
//    return Ok. The content was not usable anyway. SafeModeCounter: see safe_mode.h.
// False: the storage cannot hold a blob, or a slot could not be written (call it again).
[[nodiscard]] inline bool eraseStorage(Storage& storage) {
    if (storage.capacity() < detail::kBlobHeader) return false;
    uint8_t blank[detail::kBlobHeader];
    memset(blank, 0xFF, sizeof blank);             // like erased flash: no magic, no plausible length
    bool erased = storage.slots() > 0;
    for (uint8_t slot = 0; slot < storage.slots(); ++slot) erased = storage.write(slot, blank, sizeof blank) && erased;
    return erased;
}

}  // namespace hakit
