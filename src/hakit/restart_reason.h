#pragma once

// Restart reasons as an enum sensor (rule 8.2). The option list is a string-literal macro so that
// the discovery payload can be built at compile time; that part is usable from C.

#define HA_RESTART_REASON_OPS \
    "\"power_on\",\"external\",\"software\",\"watchdog\",\"exception\",\"deep_sleep\",\"brownout\",\"unknown\""

#ifdef __cplusplus

#include <stdint.h>

namespace hakit {

// rst_info.reason of the ESP8266 SDK: 0 power-on, 1 hardware watchdog, 2 exception,
// 3 software watchdog, 4 software restart, 5 wake from deep sleep, 6 external reset.
inline const char* restartReasonFromEsp8266(uint32_t rstInfoReason) {
    switch (rstInfoReason) {
        case 0: return "power_on";
        case 1: return "watchdog";
        case 2: return "exception";
        case 3: return "watchdog";
        case 4: return "software";
        case 5: return "deep_sleep";
        case 6: return "external";
        default: return "unknown";
    }
}

// esp_reset_reason_t of ESP-IDF: 1 POWERON, 2 EXT, 3 SW, 4 PANIC, 5 INT_WDT, 6 TASK_WDT, 7 WDT,
// 8 DEEPSLEEP, 9 BROWNOUT; 0 (UNKNOWN), 10 (SDIO) and anything newer are "unknown".
inline const char* restartReasonFromEsp32(int espResetReason) {
    switch (espResetReason) {
        case 1: return "power_on";
        case 2: return "external";
        case 3: return "software";
        case 4: return "exception";
        case 5:
        case 6:
        case 7: return "watchdog";
        case 8: return "deep_sleep";
        case 9: return "brownout";
        default: return "unknown";
    }
}

}  // namespace hakit

#endif  // __cplusplus
