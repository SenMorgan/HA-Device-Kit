# Changelog

All notable changes to this project are documented in this file.
The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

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
  with `RtcStorage` and a `FlashStorage` whose sectors are a parameter.
- Example firmware `examples/mains_minimal` with compile checks for ESP8266 and ESP32.
- Experiments for a restored registry entry, hourly and sum statistics, a user-enabled
  diagnostic and the device's area across a migration.

### Changed

- `parseIntInRange` rejects a fraction that is too small for a `double`; the number parsers and
  `JsonState::num` no longer depend on the C locale; a value that rounds to zero is written
  without a minus sign; `HAKIT_REQUIRE_STRING` reports a setting defined to nothing.
- `docs/EXPERIMENTS.md` and `docs/RULES.md`: `def_ent_id` is applied again when a deleted registry
  entry is restored, so the overrides are permanent; the migration sequence is stricter.

