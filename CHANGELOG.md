# Changelog

All notable changes to this project are documented in this file.
The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Added

- Rule 11.8 and `templates/README.template.md`: a short README of the same shape in every project, the
  details in `docs/`.
- Rule 11.7: Claude works with the `superpowers` plugin.

### Changed

- The checklist of hardware tests (layer 4) is in `docs/development.md`, no longer in the README.
- Rule 3.5: the single main entity of a device is `<platform>.<device_id>`, without the key.

## [1.0.0] - 2026-12-26

The first release. "Changed" lists what differs from the untagged versions projects were built on.

### Added

- Contract-test environment (`contract/`) on `pytest-homeassistant` and the experiments that settle
  the Home Assistant claims of the rule set (`docs/EXPERIMENTS.md`).
- The English rule set (`docs/RULES.md`).
- PlatformIO library skeleton and the first pure headers: `version.h`, `pgm.h`, `crc32.h`,
  `ids.h`, `config_check.h`, `parse.h`, `json_state.h`, with native unit tests.
- Test fakes (`src/hakit/testing/`): `FakeClock`, `FakeBroker`, `FakeSocket`, `FakePubSubClient`,
  `FakeFlash`, `FakeRtc`, `matchesGolden`.
- Discovery: `discovery_macros.h` (with `HA_MODE` and `HA_TEXT`; the diagnostics of `HA_BEGIN`
  follow `HA_OID_<key>`, except `uptime`), `discovery.h` with streamed and random-access publishing.
- Policies: `StateFilter`, `ReconnectPolicy`, `DiscoverySchedule`, `discoveryNeeded`, `Inbox`,
  `FreshnessLatch`, `WifiSelector`, `SafeModeCounter`.
- MQTT: the port concept with `canPublishNow`, `PubSubClientPort` (PubSubClient3 3.3.2 and
  PubSubClient 2.8.0), `MqttLink` with `publishIfIdle`.
- Persistence: `Storage`, `BufferStorage`, `loadBlob`, `saveBlob`; ESP glue in `esp/platform.h`
  with `RtcStorage` and a `FlashStorage` whose sectors are a parameter; `eraseStorage` to free a
  storage for a new magic.
- `HAKIT_CRASH_MARK_CALLBACK()` and `crash_mark.h`: on ESP8266 a panic, `abort`, failed assert or
  failed `new` is reported as `exception` and counts towards safe mode instead of looking like a
  deliberate restart. `RtcStorage` ranges end before the mark's blocks 126..127 (`rtc_layout.h`).
- Example firmware `examples/mains_minimal` with compile checks for ESP8266 and ESP32.
- Experiments for a restored registry entry, hourly and sum statistics, a user-enabled
  diagnostic and the device's area across a migration.
- Contract harness `hakit_contract`: contract loader (`expected.yaml` schema 1 with per-entity
  `expire_after`, `removed:` tombstones and several contract folders), `lint` with waivers that
  must each match a finding, twelve standard tests, `replay` for the testbed.
- Docker testbed (`testbed/`): Home Assistant and Mosquitto on an internal network,
  `prepare_copy.py` for a rehearsal on a copy of a configuration, and a probe that settled the
  first-state question against a real broker (`docs/EXPERIMENTS.md`, b4).
- CI: `ci.yml`, the reusable `device-ci.yml` (`contract_only`, `contract_dirs`, `pre_build`),
  `tools/check_secrets.py` (commented-out lines, PASS and TOKEN names and C++ assignments
  included), `tools/check_version.py`, `tools/check_template.py`.
- Project templates: `platformio.ini` with an `[override]` section that adds flags and feeds the
  OTA password to the firmware and to `--auth` from one value, the override example, `.gitignore`,
  the CI caller and the contract folder.
- `SafeModeCounter::storageOk()`: false when the crash count cannot be kept (storage too small, not
  ready, occupied by another blob, write failed), in which case safe mode is never entered.
- `HAKIT_RTC_RANGE_CHECK(offsetBlocks, bytes)`: a wrong RTC range stops the build.
- Safe mode in the example firmware.
- `tools/flash_image.py`: uploads a prebuilt image (a rollback) over ArduinoOTA. It takes the core
  folder from PlatformIO (or uses the only installed one when that lookup fails), refuses an image for the other chip and keeps the OTA password off the
  command line.
- `tools/check_secrets.py`: waivers in `.check-secrets-allow`, each bound to one file, one setting
  and the digest of one value.
- `docs/INTERFACES.md`, `docs/MIGRATION-CHECKLIST.md`, `CLAUDE.md`.
- `SafeModeCounter::safeModeExpired`; `WifiSelector::giveUp`, `shouldRetryPreferred`,
  `retryPreferred`; a third parameter of `PubSubClientPort::begin` for the MQTT timeout;
  `FakeBroker::denyPublish`; a build-time check of the discovery payload's JSON shape.

### Changed

- `parseIntInRange` rejects a fraction that is too small for a `double`; the number parsers and
  `JsonState::num` no longer depend on the C locale; a value that rounds to zero is written
  without a minus sign; `HAKIT_REQUIRE_STRING` reports a setting defined to nothing.
- `docs/EXPERIMENTS.md` and `docs/RULES.md`: `def_ent_id` is applied again when a deleted registry
  entry is restored, so the overrides are permanent; the migration sequence is stricter.

- A command received before the connection was lost, before `goOffline()` or before a new
  announce is dropped instead of being executed later.
- `MqttLink::poll` drops the connection when `networkUp` is false.
- `saveBlob` returns false instead of overwriting an intact blob of another magic: one storage
  holds one blob.
- `PubSubClientPort` closes the socket after a failed publish or subscribe (the client leaves
  half a packet on the wire); a packet too large for the client buffer is refused and the
  connection stays.
- `StateFilter`: a threshold of zero or less means "any difference", not "always due".
- `publishIfIdle` is a compile error where the socket cannot report its free send buffer
  (Arduino-ESP32 2.0.x) unless `HAKIT_ALLOW_BLOCKING_PUBLISH_IF_IDLE` is defined.
- `publish` and `publishIfIdle` with a text and a length do not compile: the length was taken for
  `retain`. `JsonState::integer` and `uinteger` refuse types that would lose their value.
- `loadBlob` and `saveBlob` refuse types above `HAKIT_MAX_BLOB_BYTES` (default 1024): they are copied
  to the stack.
- Return values whose loss matters are `[[nodiscard]]` (a warning where they are ignored).
- `PubSubClientPort`: a will without a payload says `offline`; without a client id no connection is
  attempted. Before, the device never connected or crashed.
- `FakePubSubClient` refuses a CONNECT the real client cannot send (null strings, larger than the
  buffer) and a streamed publish without a fitting topic; a received payload is not terminated.
- `check_secrets.py` also sees a value in parentheses, in braces and behind a line continuation.
- `parseIntInRange` is exact where `long` has 64 bits (host tests on Linux), at its limits too.
- The host tests build with gcc 13 on Linux (`-Wnonnull` in the port check of `MqttLink`).
- CI: the checkout token is not kept on disk, jobs end after 30 minutes.
- The fakes follow the real client and broker more closely: 1072 writable bytes, PubSubClient3
  buffer behaviour by default, `connect()` while connected, oversized incoming packets dropped.
