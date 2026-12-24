# ha-device-kit

Shared rules, firmware code, test fakes and contract tests for home-made Home Assistant devices
(PlatformIO, MQTT device discovery). Work in progress: the contract-test package, the CI
workflows and the project templates are not written yet.

- `docs/RULES.md`: the rule set every device follows.
- `docs/EXPERIMENTS.md`: what Home Assistant really does, settled by tests against its core code,
  including the sequence for moving a device to new unique ids without losing its history.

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

## Running the tests

```powershell
pio test -e native                                  # unit and scenario tests on the host
pio run -e example_d1_mini -e example_esp32         # compile checks, nothing is flashed
pio run -e example_d1_mini_pubsubclient2 -e example_esp32_pubsubclient2

docker build -t hakit-contract:dev contract         # Home Assistant core in a container
docker run --rm -v "${PWD}:/work" -w /work hakit-contract:dev pytest contract/experiments
```

Golden files (`*.json`) are compared byte by byte and kept with LF line ends; a file ends with
one line feed. `HAKIT_UPDATE_GOLDEN=1` rewrites them, `HAKIT_PROJECT_DIR` sets the directory
relative paths start from (default: the working directory, which is the project root under
`pio test`). A project's native environment needs `-DUNITY_INCLUDE_DOUBLE` for assertions on
`double` values.

## Notes for a project that adopts the kit

- **Broker login.** Every device logs in with its own user, equal to its slug (rule 10.8).
- **RSSI.** `HA_BEGIN` announces `rssi` disabled by default (rule 8.1). Home Assistant keeps an
  entity enabled once the owner enabled it, but a migration to new unique ids creates new
  entities: the owner enables RSSI again afterwards, otherwise nothing is recorded.
- **Old entity ids.** `#define HA_OID_<key> , "<old object id>"` keeps an entity id across the
  migration, also for `rssi`, `restart_reason` and `awake_ms` (not for `uptime`, whose meaning
  changes). These lines stay in the firmware for good.
- **Settings that lived in the EEPROM sector.** `hakit::esp::FlashStorage` takes the flash
  sectors it uses as a parameter. `defaultFlashRegion()` is the EEPROM sector plus the sector
  below it and replaces the EEPROM library. A project whose old firmware kept data in the EEPROM
  sector uses `belowEepromFlashRegion()` instead (only without a filesystem), reads the old data
  once with the EEPROM library (`EEPROM.begin(n); EEPROM.get(...); EEPROM.end();`, never
  `commit`), saves it with `saveBlob` and from then on never touches the EEPROM sector. That
  one-time reader is project code. On ESP32, flash settings are the project's business (NVS);
  `BufferStorage` over an `RTC_NOINIT_ATTR` array gives reset-surviving state.
- **Never blocking while something moves.** `MqttLink::publishIfIdle()` sends only when the
  socket can take the packet at once. This works on ESP8266; on Arduino-ESP32 2.0.x the socket
  cannot tell and the call behaves like `publish()` (`PubSubClientPort::canTellWritable()`).
- **`link` is taken.** Do not name a global `link`: `unistd.h` declares a function of that name.
