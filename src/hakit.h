#pragma once

// HA-Device-Kit: umbrella include for the pure headers (no board header, host-compatible).
// ESP glue lives in <hakit/esp/platform.h>, test fakes in <hakit/testing/...>.

#include "hakit/version.h"
#include "hakit/pgm.h"
#include "hakit/crc32.h"
#include "hakit/ids.h"
#include "hakit/config_check.h"
#include "hakit/parse.h"
#include "hakit/json_state.h"
#include "hakit/restart_reason.h"
#include "hakit/discovery.h"
#include "hakit/persist.h"
#include "hakit/state_filter.h"
#include "hakit/reconnect_policy.h"
#include "hakit/discovery_schedule.h"
#include "hakit/inbox.h"
#include "hakit/freshness_latch.h"
#include "hakit/wifi_selector.h"
#include "hakit/safe_mode.h"
#include "hakit/crash_mark.h"
#include "hakit/rtc_layout.h"
#include "hakit/mqtt_port.h"
#include "hakit/pubsubclient_port.h"
#include "hakit/mqtt_link.h"

// Not included here: "hakit/discovery_macros.h" needs the project identity macros first.
