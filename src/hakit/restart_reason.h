#pragma once

// Restart reasons as an enum sensor (rule 8.2). The option list is a string-literal macro so that
// the discovery payload can be built at compile time; it is usable from C.

#define HA_RESTART_REASON_OPS \
    "\"power_on\",\"external\",\"software\",\"watchdog\",\"exception\",\"deep_sleep\",\"brownout\",\"unknown\""
