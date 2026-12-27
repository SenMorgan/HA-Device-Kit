# HA-Device-Kit
[![CI](https://github.com/SenMorgan/HA-Device-Kit/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/SenMorgan/HA-Device-Kit/actions/workflows/ci.yml) [![Build with PlatformIO](https://img.shields.io/badge/Build%20with-PlatformIO-orange)](https://platformio.org/) [![License: MIT](https://img.shields.io/badge/License-MIT-brightgreen.svg)](https://opensource.org/licenses/MIT)

Shared rules, firmware code, test fakes, contract tests, CI and templates for home-made Home
Assistant devices (PlatformIO, MQTT device discovery). Home Assistant 2026.12.2 or newer.

## Features

- **One rule set** for names, topics, availability, reliability and releases, proven against Home Assistant's own code.
- **A firmware library** for ESP8266 and ESP32, whose logic also runs in tests on the computer.
- **Contract tests**: a real Home Assistant core reads the discovery message and the states of a device.
- **Templates** for a new project: PlatformIO settings, CI, contract tests and the README.
- **Tools** that look for passwords in tracked files, compare version numbers and flash a ready image.

## Quick start

1. In the `platformio.ini` of the device:

   ```ini
   lib_deps = https://github.com/SenMorgan/HA-Device-Kit.git#v1.0.0
   ```

2. Copy the files from `templates/`.
3. Write the device after the model in `examples/mains_minimal/`.

Every step, for a new device and for one Home Assistant already knows: [docs/ADOPTING.md](docs/ADOPTING.md).

## The library

Header-only C++17 under `src/hakit/`. Everything outside `esp/` is pure: time comes in as a
`uint32_t` argument, MQTT and storage are reached through two small ports, so the same code runs
on ESP8266, ESP32 and in host tests.

| Header | What it is |
|---|---|
| `discovery_macros.h`, `discovery.h` | The discovery payload as one compile-time string; streamed, never sent partially |
| `json_state.h`, `parse.h` | Writer for the JSON state document; strict parsers for commands |
| `state_filter.h`, `freshness_latch.h` | Publish on change with a heartbeat; "is the last reading still fresh" |
| `reconnect_policy.h`, `discovery_schedule.h`, `inbox.h` | 5 to 60 s reconnect pause; when states follow discovery; bounded command queue |
| `mqtt_port.h`, `pubsubclient_port.h`, `mqtt_link.h` | The MQTT port, its adapter for PubSubClient3 3.3.2 and PubSubClient 2.8.0, and the connection manager for mains-powered devices |
| `persist.h`, `safe_mode.h` | Versioned, CRC-protected settings in two flash slots or one RTC slot; the crash-boot counter behind safe mode |
| `wifi_selector.h` | Non-blocking choice among up to three WiFi networks |
| `restart_reason.h`, `esp/platform.h` | Restart reason tokens; ESP8266/ESP32 glue (uptime, serial number, TCP timeout, RTC and flash storage) |
| `testing/*.h` | Fake clock, broker, PubSubClient, flash and RTC memory, golden-file comparison |

`examples/mains_minimal/` is a complete mains-powered device: `app.h` holds the logic and runs
unchanged in `test/test_scenario_mains`, `main.cpp` is the board glue.

## Documentation

| Page | What is in it |
|---|---|
| [Rules](docs/RULES.md) | the rule set every device follows |
| [Adopting the kit](docs/ADOPTING.md) | the steps for a project, and what to watch out for |
| [Interfaces](docs/INTERFACES.md) | every public name of the kit, signatures only: the reference for a project |
| [Experiments](docs/EXPERIMENTS.md) | what Home Assistant really does, settled by tests against its core code and a real broker |
| [Migration checklist](docs/MIGRATION-CHECKLIST.md) | how a device adopts the kit and moves to new unique ids without losing its history |
| [Testbed](testbed/README.md) | the isolated Home Assistant for rehearsing a migration |
| [Development](docs/DEVELOPMENT.md) | running the tests, the contract harness |
| [Changelog](CHANGELOG.md) | what changed in each version |

## Copyright

Copyright (c) 2026 Sen Morgan. Licensed under the MIT license, see [LICENSE](LICENSE).
