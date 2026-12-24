#pragma once

// ESP8266 / ESP32 (Arduino) glue: the only kit header that includes board headers.
// Everything here is thin; the logic it feeds is tested on the host.

#if defined(ARDUINO) && (defined(ESP8266) || defined(ESP32))

#include <Arduino.h>
#include <stdio.h>

#if defined(ESP8266)
#include <ESP8266WiFi.h>
extern "C" {
#include <user_interface.h>
extern uint32_t _EEPROM_start;                         // linker symbols of the flash layout
extern uint32_t _FS_start;
extern uint32_t _FS_end;
}
#else
#include <WiFi.h>
#include <esp_system.h>
#include <esp_timer.h>
#endif

#include "../crash_mark.h"
#include "../persist.h"
#include "../restart_reason.h"
#include "../rtc_layout.h"

namespace hakit {
namespace esp {

#if defined(ESP32)
// A token of HA_RESTART_REASON_OPS for the restart that led to this boot.
inline const char* restartReason() { return restartReasonFromEsp32(static_cast<int>(esp_reset_reason())); }

// The ESP32 reset reason already says "exception" after a panic: nothing to add.
#define HAKIT_CRASH_MARK_CALLBACK() static_assert(true, "")
#endif

// Seconds since boot from the 64-bit microsecond clock: no rollover after 49.7 days.
inline uint32_t uptimeSeconds() {
#if defined(ESP8266)
    return static_cast<uint32_t>(micros64() / 1000000ULL);
#else
    return static_cast<uint32_t>(esp_timer_get_time() / 1000000LL);
#endif
}

// 12 lowercase hex digits of the station MAC address, for makeDiscoverySource().
inline void serialNumber(char out[13]) {
    uint8_t mac[6] = {0, 0, 0, 0, 0, 0};
    WiFi.macAddress(mac);
    snprintf(out, 13, "%02x%02x%02x%02x%02x%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

// Upper bound for the TCP connect and for blocking socket I/O (rule 9.2: 2000 ms).
// ESP8266 core 3.x: WiFiClient::setTimeout() takes milliseconds and bounds connect() and write().
// ESP32 core 2.0.x: WiFiClient::setTimeout() takes SECONDS (it bounds connect() and sets the socket
// send/receive timeouts), so the value is rounded up to whole seconds: 2000 ms -> 2 s.
// ESP32 core 3.x: setConnectionTimeout() takes milliseconds.
template <class Sock>
void setTcpTimeout(Sock& sock, uint16_t ms) {
#if defined(ESP8266)
    sock.setTimeout(ms);
#elif defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
    sock.setConnectionTimeout(ms);
    sock.setTimeout(ms);
#else
    sock.setTimeout((static_cast<uint32_t>(ms) + 999) / 1000);
#endif
}

#if defined(ESP8266)

// ---- RTC user memory: survives a reset and deep sleep, not a power cut --------------------------

// One slot in RTC user memory. Give every user its own range:
//   RtcStorage safeModeRtc(kRtcFirstFreeBlock, 20);            // blocks 32..36
//   RtcStorage stateRtc(kRtcFirstFreeBlock + 5, 64);           // blocks 37..52
//   HAKIT_RTC_RANGE_CHECK(kRtcFirstFreeBlock + 5, 64);         // a wrong range stops the build
// Blocks 126..127 belong to the crash mark: a range that reaches them has capacity 0 (rtc_layout.h).
class RtcStorage : public Storage {
public:
    // offsetBlocks: first 4-byte block, at least kRtcFirstFreeBlock; the range ends before
    // kRtcCrashMarkBlock. bytes: a multiple of 4. An invalid range has capacity 0.
    RtcStorage(uint32_t offsetBlocks, size_t bytes) : offset_(offsetBlocks), bytes_(bytes & ~static_cast<size_t>(3)) {
        if (!isProjectRtcRange(offset_, bytes_)) bytes_ = 0;
    }

    uint8_t slots() const override { return 1; }
    size_t capacity() const override { return bytes_; }

    bool read(uint8_t slot, uint8_t* out, size_t length) override {
        if (slot != 0 || length > bytes_) return false;
        for (size_t done = 0; done < length; done += 4) {          // word by word: out need not be aligned
            uint32_t word = 0;
            if (!ESP.rtcUserMemoryRead(offset_ + done / 4, &word, 4)) return false;
            memcpy(out + done, &word, length - done < 4 ? length - done : 4);
        }
        return true;
    }

    bool write(uint8_t slot, const uint8_t* data, size_t length) override {
        if (slot != 0 || length > bytes_) return false;
        for (size_t done = 0; done < length; done += 4) {
            uint32_t word = 0;
            memcpy(&word, data + done, length - done < 4 ? length - done : 4);
            if (!ESP.rtcUserMemoryWrite(offset_ + done / 4, &word, 4)) return false;
        }
        return true;
    }

protected:
    struct Reserved {};                                // the kit's own ranges, not checked
    RtcStorage(Reserved, uint32_t offsetBlocks, size_t bytes) : offset_(offsetBlocks), bytes_(bytes) {}

private:
    uint32_t offset_;
    size_t bytes_;
};

namespace detail {
struct CrashMarkStorage : RtcStorage {
    CrashMarkStorage() : RtcStorage(Reserved(), kRtcCrashMarkBlock, kCrashMarkBytes) {}
};
}  // namespace detail

// ---- Restart reason and crash mark -------------------------------------------------------------

// A token of HA_RESTART_REASON_OPS for the restart that led to this boot; "exception" also for a
// crash that left a crash mark. The mark is consumed by the first call, so every call of one boot
// gives the same answer. Call it in every boot.
inline const char* restartReason() {
    static const char* const reason = [] {
        detail::CrashMarkStorage mark;
        return consumeCrashMark(mark, restartReasonFromEsp8266(ESP.getResetInfoPtr()->reason));
    }();
    return reason;
}

// For custom_crash_callback() only. A project with a callback of its own calls this inside it,
// instead of writing HAKIT_CRASH_MARK_CALLBACK().
inline void markCrashFromCallback(const struct rst_info* info) {
    detail::CrashMarkStorage mark;
    (void)markCrash(mark, info->reason);           // nobody left to tell
}

// Write once, at file scope of the src/ file that contains setup(): without it a panic on ESP8266 is
// reported as "software" and never reaches safe mode. NOT in lib/: PlatformIO archives libraries and
// the core's weak custom_crash_callback() already satisfies the reference, so a file there that
// holds only the macro is silently left out. Check the ELF:
//   xtensa-lx106-elf-nm firmware.elf | grep " custom_crash_callback$"     // T: there, W: missing
// A second definition in src/ is a compile or link error.
#define HAKIT_CRASH_MARK_CALLBACK()                                                                    \
    extern "C" void custom_crash_callback(struct rst_info* info, uint32_t, uint32_t) {                 \
        ::hakit::esp::markCrashFromCallback(info);                                                     \
    }                                                                                                  \
    static_assert(true, "")

// ---- Flash sectors for settings ---------------------------------------------------------------

constexpr size_t kFlashSectorBytes = 4096;

// Sector number of an address of the flash layout (a linker symbol).
inline uint32_t flashSectorOf(const uint32_t* linkerSymbol) {
    return (reinterpret_cast<uint32_t>(linkerSymbol) - 0x40200000u) / kFlashSectorBytes;
}

// The sector the EEPROM library uses.
inline uint32_t eepromSector() { return flashSectorOf(&_EEPROM_start); }

// Which sectors a FlashStorage uses: sectorCount sectors from firstSector, one slot per sector.
struct FlashRegion {
    uint32_t firstSector;
    uint8_t sectorCount;                               // 1 or 2 (two give power-cut safety)
    bool allowFilesystemSpace;                         // true only in a project that never mounts LittleFS/SPIFFS
};

// The default: the EEPROM sector and the sector below it. Replaces the EEPROM library in a new
// project. The sector below must be the gap between the filesystem and the EEPROM sector
// (flash layouts with a filesystem, e.g. 4m1m), otherwise begin() fails.
inline FlashRegion defaultFlashRegion() { return FlashRegion{eepromSector() - 1, 2, false}; }

// For a project whose old firmware kept data in the EEPROM sector: the two sectors BELOW it, so
// the legacy sector stays untouched and can be read once with the EEPROM library
// (EEPROM.begin(n); EEPROM.get(...); EEPROM.end(); never commit). The lower of the two sectors is
// the last sector of the filesystem area, so this is only for projects without a filesystem.
inline FlashRegion belowEepromFlashRegion() { return FlashRegion{eepromSector() - 2, 2, true}; }

class FlashStorage : public Storage {
public:
    FlashStorage() : region_(defaultFlashRegion()) {}
    explicit FlashStorage(const FlashRegion& region) : region_(region) {}

    // False when the region is not safe to write: it reaches into sketch / OTA space, above the
    // EEPROM sector (RF calibration and SDK data), or into the filesystem without
    // allowFilesystemSpace. Nothing is read or written before begin() returned true: until then the
    // storage has no slots, loadBlob says Empty and saveBlob false.
    [[nodiscard]] bool begin() {
        ready_ = false;
        if (region_.sectorCount == 0 || region_.sectorCount > 2) return false;
        const uint32_t fsStart = flashSectorOf(&_FS_start);
        const uint32_t fsEnd = flashSectorOf(&_FS_end);        // first sector behind the filesystem
        for (uint8_t i = 0; i < region_.sectorCount; ++i) {
            const uint32_t sector = region_.firstSector + i;
            if (sector < fsStart || sector > eepromSector()) return false;
            if (sector < fsEnd && !region_.allowFilesystemSpace) return false;
        }
        ready_ = true;
        return true;
    }

    uint8_t slots() const override { return ready_ ? region_.sectorCount : 0; }
    size_t capacity() const override { return kFlashSectorBytes; }

    bool read(uint8_t slot, uint8_t* out, size_t length) override {
        if (!ready_ || slot >= region_.sectorCount || length > kFlashSectorBytes) return false;
        return ESP.flashRead((region_.firstSector + slot) * kFlashSectorBytes, out, length);
    }

    bool write(uint8_t slot, const uint8_t* data, size_t length) override {
        if (!ready_ || slot >= region_.sectorCount || length > kFlashSectorBytes) return false;
        const uint32_t sector = region_.firstSector + slot;
        return ESP.flashEraseSector(sector) && ESP.flashWrite(sector * kFlashSectorBytes, data, length);
    }

private:
    FlashRegion region_;
    bool ready_ = false;
};

#endif  // ESP8266

}  // namespace esp
}  // namespace hakit

#endif  // ARDUINO && (ESP8266 || ESP32)
