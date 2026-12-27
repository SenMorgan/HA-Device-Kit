# Adopting the kit

Paths are relative to the root of this repository.

## Steps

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
