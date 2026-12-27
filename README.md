# HA-Device-Kit

Shared rules, firmware code, test fakes, contract tests, CI and templates for home-made Home
Assistant devices (PlatformIO, MQTT device discovery). Home Assistant 2026.12.2 or newer.

| Document | What |
|---|---|
| `docs/RULES.md` | the rule set every device follows |
| `docs/INTERFACES.md` | every public name of the kit, signatures only: the reference for a project |
| `docs/EXPERIMENTS.md` | what Home Assistant really does, settled by tests against its core code and a real broker |
| `docs/MIGRATION-CHECKLIST.md` | how a device adopts the kit and moves to new unique ids without losing its history |
| `testbed/README.md` | the isolated Home Assistant for rehearsing a migration |

## Adopting the kit

1. A device that Home Assistant already knows: follow `docs/MIGRATION-CHECKLIST.md` from section 1. A
   new device has no old contract to keep: start at section 2 and leave out what concerns
   `HA_OID_`, old topics and the rehearsal.
2. Copy `templates/platformio.ini`, `templates/platformio_override.ini.example`,
   `templates/gitignore` (as `.gitignore`), `templates/ci.yml` (as `.github/workflows/ci.yml`) and
   `templates/contract/`. `templates/README.template.md` becomes the project's `README.md`
   (rule 11.8). The library line is

   ```ini
   lib_deps = https://github.com/SenMorgan/HA-Device-Kit.git#v1.0.0
   ```

   Pin an exact tag; move to a newer one only in the project's own next release.
3. Copy `platformio_override.ini.example` to `platformio_override.ini` (git-ignored) and fill it
   in. It only adds flags to the tracked ones; one `ota_password` value feeds the firmware and
   the upload (`--host_port=41000` is always passed, so a firewall rule can name the port).
4. Write the device on the kit: `examples/mains_minimal/` is the model, safe mode included. The
   example keeps `def.h` next to `main.cpp`; a project keeps it in `lib/defs/`, where the reusable
   workflow looks for the version (otherwise set its input `version_file`).
5. Write the native golden test, without which `contract/discovery.json` does not exist and
   `pio test -e native` has nothing to run: `test_discovery_matches_golden` in
   `test/test_scenario_mains/test_main.cpp`, with the path `contract/discovery.json`. Create the
   file with `HAKIT_UPDATE_GOLDEN=1` (`docs/INTERFACES.md`, section 2.4).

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
docker run --rm -v "${PWD}:/work" -w /work hakit-contract:dev pytest contract/experiments contract/tests examples/mains_minimal/contract -q
docker run --rm -v "${PWD}:/work" -w /work hakit-contract:dev python -m hakit_contract.lint examples/mains_minimal/contract

python tools/check_secrets.py .                     # no credentials in tracked files
python tools/check_version.py --tag v1.0.0 --kit    # the three version numbers agree
python tools/check_template.py --show               # how the template resolves its override file
```

## The contract harness

A project keeps a folder `contract/` with `discovery.json` (written by its native golden test),
`expected.yaml` (what Home Assistant must make of it) and a two-line `test_contract.py`. The
standard tests announce the payload to real Home Assistant core code and check the entities,
their metadata, state samples, availability, expiry, controls, events and removal; the lint
checks the payload against the rule set. A rule that does not apply to a device is waived in
`lint_waivers.yaml` with a reason, and a waiver that matches nothing fails. Schema and commands:
`docs/INTERFACES.md`, section 4.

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
  socket can take the packet at once. This works on ESP8266, for packets of up to 1072 bytes. On
  Arduino-ESP32 2.0.x the socket cannot tell, and the call is a compile error unless the project
  defines `HAKIT_ALLOW_BLOCKING_PUBLISH_IF_IDLE`.
- **One storage, one blob.** A `Storage` (both of its slots) belongs to one magic number. A second
  kind of data, and `SafeModeCounter`, need a storage of their own; `saveBlob` returns false
  rather than overwrite an intact blob of another magic. After a layout change, `eraseStorage`
  frees storage the project owns (`docs/INTERFACES.md`, section 3.11).
- **A failed publish closes the connection.** The client libraries leave half a packet on the
  wire, so the port closes the socket and `MqttLink` connects again after the usual pause.
- **Commands do not survive a disconnect.** What was received before the connection was lost is
  dropped; a non-idempotent command topic is also cleared on the broker at every connect (for a
  cover both `<slug>/cover/set` and `<slug>/cover/position/set`, which `<slug>/+/set` does not
  match), for which the device's login needs write access to its own `/set` topics.
- **One translation unit includes the discovery header**, otherwise the payload is stored twice.
- **`link` is taken.** Do not name a global `link`: `unistd.h` declares a function of that name.
