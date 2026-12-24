// Class B device: no availability, retained commands, exp_aft from the longest interval,
// object ids taken over from the previous firmware.

#define HAKIT_SLUG           "pool-thermometer"
#define HAKIT_DEVICE_ID      "pool_thermometer"
#define HAKIT_DEVICE_CLASS   'B'
#define HAKIT_FW_VERSION     "2.0.0"
#define HAKIT_REPO_URL       "https://github.com/SenMorgan/Pool-Thermometer"
#define HAKIT_EXPIRE_AFTER_S 1860

// What a project keeps in lib/defs/migration_ids.h (rule 12.1). The diagnostics follow it too.
#define HA_OID_water_temperature , "pool_monitor_upper_water_temperature"
#define HA_OID_rssi , "pool_monitor_rssi"

#include <hakit/config_check.h>
#include <hakit/discovery.h>
#include <hakit/discovery_macros.h>

#include "class_b.h"

HAKIT_CHECK_IDS();
HAKIT_DISCOVERY(kB,
    HA_BEGIN("Pool Thermometer", "SenMorgan (DIY)", "ESP-12F + DS18B20", "rev2")
    HA_SENSOR(water_temperature, HA_MEASUREMENT("temperature", "°C", 1))
    HA_SWITCH(light, HA_NAME("Light"))
    HA_NUMBER(interval, 1, 60, 1, HA_NAME("Interval") HA_UNIT("min") HA_MODE("box") HA_CONFIG)
    HA_TEXT(label, HA_NAME("Label") HA_CONFIG)
    HA_END);

const char* classBPayload() { return kB; }
size_t classBLength() { return sizeof kB - 1; }
const char* classBDiscoveryTopic() { return HA_TOPIC_DISCOVERY; }
const char* classBLightSetTopic() { return HA_TOPIC_SET(light); }
