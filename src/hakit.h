#pragma once

// ha-device-kit: umbrella include for the pure headers (no board header, host-compatible).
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

// Not included here: "hakit/discovery_macros.h" needs the project identity macros first.
