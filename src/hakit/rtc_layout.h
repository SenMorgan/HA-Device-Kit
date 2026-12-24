#pragma once

// The layout of ESP8266 RTC user memory, in 4-byte blocks. Pure: esp/platform.h uses it.

#include <stddef.h>
#include <stdint.h>

namespace hakit {
namespace esp {

constexpr uint32_t kRtcFirstFreeBlock = 32;            // blocks 0..31 belong to eboot (the OTA command)
constexpr uint32_t kRtcBlocks = 128;                   // 512 bytes
constexpr uint32_t kRtcCrashMarkBlock = 126;           // the crash mark, blocks 126..127 (crash_mark.h)

// Blocks a project may use: kRtcFirstFreeBlock up to the crash mark, with or without the mark.
// bytes: a multiple of 4.
constexpr bool isProjectRtcRange(uint32_t offsetBlocks, size_t bytes) {
    return offsetBlocks >= kRtcFirstFreeBlock && offsetBlocks <= kRtcCrashMarkBlock &&
           bytes / 4 <= kRtcCrashMarkBlock - offsetBlocks;
}

}  // namespace esp
}  // namespace hakit

// Stops the build when an RtcStorage of this range would have capacity 0 (or lose the bytes behind
// the last full block). At file scope, next to the RtcStorage, with constants:
//   HAKIT_RTC_RANGE_CHECK(kSafeModeBlock, hakit::SafeModeCounter::kStorageBytes);
#define HAKIT_RTC_RANGE_CHECK(offsetBlocks, bytes)                                                     \
    static_assert((bytes) > 0 && (bytes) % 4 == 0 && ::hakit::esp::isProjectRtcRange((offsetBlocks), (bytes)), \
                  "RTC range " #offsetBlocks ", " #bytes ": it must be a multiple of 4 bytes within blocks 32..125")
