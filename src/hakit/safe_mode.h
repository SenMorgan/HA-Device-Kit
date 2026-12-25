#pragma once

// Safe mode (rule 9.7): after several restarts in a row that were caused by a crash, the firmware
// should start only WiFi and OTA, so that a broken build can still be replaced.
// This class is the counter and the decision. What safe mode does is project code.
//
//   hakit::esp::RtcStorage rtc(hakit::esp::kRtcFirstFreeBlock, 20);   // 16 bytes header + 4
//   hakit::SafeModeCounter safeMode(rtc);
//   // setup(), before anything that can crash:
//   if (safeMode.begin(hakit::esp::restartReason(), millis())) { startWifiAndOtaOnly(); return; }
//   if (!safeMode.storageOk()) Serial.println("safe mode is out of order");   // or report it
//   // loop():
//   safeMode.poll(millis());
//   // loop() of safe mode: leave it after a while, or a device nobody updates stays dark for good.
//   if (safeMode.safeModeExpired(millis(), 10 * 60000UL)) ESP.restart();   // "software" resets the count
//
// A blob of another magic in this storage (an older firmware used the same RTC range for something
// else) makes every store fail: safe mode is then never entered, and storageOk() is false. When the
// range belongs to the counter alone, free it before begin():
//   uint32_t record;            // the size of the counter's record
//   if (hakit::loadBlob(rtc, hakit::SafeModeCounter::kMagic, hakit::SafeModeCounter::kVersion, record) !=
//       hakit::LoadResult::Ok) (void)hakit::eraseStorage(rtc);   // storageOk() tells
// Without a valid record there is no count to lose.
//
// Rules:
//  - "watchdog" and "exception" count as a crash; the count survives in RTC memory.
//  - ESP8266: a panic, abort, assert or failed new counts only in a project that has
//    HAKIT_CRASH_MARK_CALLBACK() (esp/platform.h); without it the chip calls them "software".
//  - "power_on", "external", "software" (also the restart after an OTA update) and "deep_sleep"
//    reset the count; so does a power cut (RTC memory is lost).
//  - Any other reason ("brownout", "unknown", a null pointer) neither counts nor resets: a weak
//    supply is not a firmware fault, but it must not hide the crashes around it either.
//  - threshold crashes in a row -> safe mode. Outside safe mode, running for stableAfterMs
//    resets the count (one RTC write). In safe mode the count stays, so the device remains
//    reachable for an update until it is restarted cleanly. safeModeExpired() tells the project
//    when to do that; after the restart the firmware runs normally and has threshold crashes
//    again before the next safe mode.

#include <stdint.h>
#include <string.h>

#include "persist.h"

namespace hakit {

class SafeModeCounter {
public:
    static constexpr uint32_t kMagic = 0x534D4331;     // "SMC1"
    static constexpr uint16_t kVersion = 1;
    static constexpr size_t kStorageBytes = 20;        // what the storage slot must hold

    // storage: one slot of reset-surviving memory with at least kStorageBytes.
    explicit SafeModeCounter(Storage& storage, uint8_t threshold = 3, uint32_t stableAfterMs = 60000)
        : storage_(storage), threshold_(threshold == 0 ? 1 : threshold), stableAfterMs_(stableAfterMs) {}

    // Once per boot, before anything that can crash. restartReason: a token of restart_reason.h.
    // Returns true when the device must enter safe mode.
    [[nodiscard]] bool begin(const char* restartReason, uint32_t now) {
        Record record = {0, {0, 0, 0}};
        const bool valid = loadBlob(storage_, kMagic, kVersion, record) == LoadResult::Ok;
        const uint8_t before = valid ? record.count : 0;
        storageOk_ = valid;                        // store() decides again
        count_ = before;
        if (is(restartReason, "watchdog") || is(restartReason, "exception")) {
            if (count_ < 255) ++count_;
        } else if (is(restartReason, "power_on") || is(restartReason, "external") || is(restartReason, "software") ||
                   is(restartReason, "deep_sleep")) {
            count_ = 0;
        }
        // Without a record of ours one is written even for a count of 0: it proves that the storage keeps it.
        if (count_ != before || !valid) store();
        storageOk_ = storageOk_ && storageIsUsable();
        startedAt_ = now;
        settled_ = count_ == 0;
        safeMode_ = count_ >= threshold_;
        return safeMode_;
    }

    // Call regularly. After stableAfterMs outside safe mode the crash count is reset, once.
    void poll(uint32_t now) {
        if (settled_ || safeMode_ || now - startedAt_ < stableAfterMs_) return;
        settled_ = true;
        count_ = 0;
        store();
    }

    // Leaves safe mode and forgets the crashes (e.g. on a button press).
    void clear() {
        if (count_ != 0) {
            count_ = 0;
            store();
        }
        settled_ = true;
        safeMode_ = false;
    }

    // In safe mode for afterMs or longer: time to restart and try the normal firmware again.
    // Always false outside safe mode. Call it at least once per 49 days (any loop does).
    bool safeModeExpired(uint32_t now, uint32_t afterMs) const { return safeMode_ && now - startedAt_ >= afterMs; }

    // Valid after begin(). False: the count cannot be kept, so safe mode will never be entered. The
    // storage is too small (an RtcStorage with an invalid range has capacity 0), not ready (FlashStorage
    // before begin()), holds a blob of another magic, or the last write failed. True is proven: begin()
    // found a record of an earlier boot or has just written one and read it back.
    bool storageOk() const { return storageOk_; }

    bool safeMode() const { return safeMode_; }
    uint8_t crashBoots() const { return count_; }      // crashes in a row, including this boot

private:
    struct Record {
        uint8_t count;
        uint8_t reserved[3];
    };

    static bool is(const char* reason, const char* token) { return reason != nullptr && strcmp(reason, token) == 0; }

    void store() {
        const Record record = {count_, {0, 0, 0}};
        Record stored = {0, {0, 0, 0}};
        storageOk_ = saveBlob(storage_, kMagic, kVersion, record) &&               // on failure only the count is lost
                     loadBlob(storage_, kMagic, kVersion, stored) == LoadResult::Ok && stored.count == count_;
    }

    // The conditions under which saveBlob refuses; nothing is written.
    bool storageIsUsable() const {
        if (storage_.slots() == 0 || storage_.capacity() < kStorageBytes) return false;
        uint8_t image[kStorageBytes];
        for (uint8_t slot = 0; slot < storage_.slots(); ++slot) {
            if (!storage_.read(slot, image, sizeof image)) return false;
            if (detail::readSlot(storage_, slot, kMagic, kVersion, image, sizeof(Record)).kind == detail::SlotKind::Foreign) return false;
        }
        return true;
    }

    Storage& storage_;
    uint8_t threshold_;
    uint32_t stableAfterMs_;
    uint32_t startedAt_ = 0;
    uint8_t count_ = 0;
    bool settled_ = true;
    bool safeMode_ = false;
    bool storageOk_ = false;
};

}  // namespace hakit
