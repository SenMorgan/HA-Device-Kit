#pragma once

// Everything Home Assistant learns about the device, in one place.

#include "def.h"

#include <hakit/config_check.h>
#include <hakit/discovery.h>
#include <hakit/discovery_macros.h>

HAKIT_CHECK_IDS();
HAKIT_DISCOVERY(kDiscoveryPayload,
    HA_BEGIN("Mains Minimal", "HA-Device-Kit", "Example board", "rev1")
    HA_SENSOR(temperature, HA_MEASUREMENT("temperature", "°C", 1))
    HA_SWITCH(relay, HA_NAME("Relay"))
    HA_END);
