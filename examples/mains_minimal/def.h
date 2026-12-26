#pragma once

// Identity of the device (macros only, so that C files and the discovery macros can use it).
// A second unit of the same device overrides HAKIT_SLUG and HAKIT_DEVICE_ID in
// platformio_override.ini (rule 3.6).

#ifndef HAKIT_SLUG
#define HAKIT_SLUG          "mains-minimal"
#endif
#ifndef HAKIT_DEVICE_ID
#define HAKIT_DEVICE_ID     "mains_minimal"
#endif
#define HAKIT_DEVICE_CLASS  'M'
#define HAKIT_FW_VERSION    "1.0.0"
#define HAKIT_REPO_URL      "https://github.com/SenMorgan/HA-Device-Kit"
