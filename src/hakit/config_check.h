#pragma once

// Build-time checks of mandatory settings (rule 10.3): an empty value stops the build
// with a message that says where to set it.

#include "ids.h"

// Place once after the identity macros are defined. Use as a statement: HAKIT_CHECK_IDS();
#define HAKIT_CHECK_IDS()                                                                            \
    static_assert(hakit::isSlug(HAKIT_SLUG),                                                         \
                  "HAKIT_SLUG must be kebab-case: lower-case letters, digits and single hyphens, "  \
                  "1 to 40 characters (rule 3.1)");                                                 \
    static_assert(hakit::isDeviceIdOf(HAKIT_DEVICE_ID, HAKIT_SLUG),                                  \
                  "HAKIT_DEVICE_ID must be HAKIT_SLUG with '-' replaced by '_' (rule 3.2)")

// For a setting that is a string literal, e.g. HAKIT_REQUIRE_STRING(WIFI_SSID);
// Also catches a setting defined to nothing (-DWIFI_SSID=).
#define HAKIT_REQUIRE_STRING(NAME)                                                                   \
    static_assert(hakit::notEmpty("" NAME),                                                             \
                  #NAME " is empty, set it in platformio_override.ini (see platformio_override.ini.example)")

// For a setting that is a number, e.g. HAKIT_REQUIRE_NONZERO(MQTT_PORT);
#define HAKIT_REQUIRE_NONZERO(NAME)                                                                  \
    static_assert((NAME + 0) != 0,                                                                       \
                  #NAME " is empty, set it in platformio_override.ini (see platformio_override.ini.example)")
