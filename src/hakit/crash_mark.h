#pragma once

// The crash mark (rule 9.7). On ESP8266 (core 3.1.2) a panic, abort, failed assert, failed new
// and stack smashing restart through the SDK's system_restart_local(), which records "software":
// the same reason as ESP.restart() and an OTA update, which reset the crash count. So the crash
// handler leaves two words in RTC memory, and the next boot reports "exception" instead.
//
// A project does not call these: it writes HAKIT_CRASH_MARK_CALLBACK() of esp/platform.h.
// ESP32 needs none of this: its reset reason after a panic is already "exception".

#include <stdint.h>
#include <string.h>

#include "persist.h"

namespace hakit {

constexpr uint32_t kCrashMarkMagic = 0x484B4331;       // "HKC1"
constexpr size_t kCrashMarkBytes = 8;                  // the magic and its complement, no blob header

// For the crash handler: no heap, no flash writes. reason: rst_info.reason as the handler gets it.
// Only the two codes the core adds for its own crashes are marked (253 stack smashing, 254 panic,
// abort, assert, new): the SDK's codes either survive the restart or are no crash.
// storage: reset-surviving memory of its own. True: the mark was written.
[[nodiscard]] inline bool markCrash(Storage& storage, uint32_t reason) {
    if (reason != 253 && reason != 254) return false;
    const uint32_t mark[2] = {kCrashMarkMagic, ~kCrashMarkMagic};
    return storage.write(0, reinterpret_cast<const uint8_t*>(mark), sizeof mark);
}

// The mark stays until a boot reads it: one left behind by firmware that never calls
// restartReason() can later turn one deliberate restart into one counted crash.
//
// Once per boot. Removes a mark, if there is one, and returns the restart reason to report:
// "exception" for a marked boot that the chip calls "software", otherwise restartReason as it is.
// Without a mark nothing is written.
inline const char* consumeCrashMark(Storage& storage, const char* restartReason) {
    uint32_t mark[2] = {0, 0};
    if (!storage.read(0, reinterpret_cast<uint8_t*>(mark), sizeof mark) || mark[0] != kCrashMarkMagic ||
        mark[1] != ~kCrashMarkMagic) {
        return restartReason;
    }
    const uint32_t none[2] = {0, 0};
    storage.write(0, reinterpret_cast<const uint8_t*>(none), sizeof none);
    return restartReason != nullptr && strcmp(restartReason, "software") == 0 ? "exception" : restartReason;
}

}  // namespace hakit
