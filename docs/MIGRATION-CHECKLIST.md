# Migration checklist

One device at a time. The section numbers are stable: they are cited as
"checklist §N". Rule numbers refer to `docs/RULES.md`, experiment ids to `docs/EXPERIMENTS.md`,
names to `docs/INTERFACES.md`.

## 1. Before touching code

- [ ] Write or update the project's `CLAUDE.md` first, and read the project's saved Claude
      memory if earlier work was done there (rule 11.7).
- [ ] Record the current contract from Home Assistant: every entity id, unique id, unit, device
      class and state class.
- [ ] Record every setting the user changed: customised entity ids, names, icons, areas, labels,
      disabled, enabled or hidden entities; the device's area and name.
- [ ] Record every topic the old firmware uses, every old discovery topic, and every retained
      topic on the broker under the old root.
- [ ] Search automations, scripts and dashboards for the old topics, for `device_id:` and for
      32-character hex registry ids. Device and entity registry ids change even when entity ids
      are kept: device triggers, conditions and actions built in the UI must be rebuilt on entity
      ids (rule 13).
- [ ] Decide slug, device id and keys (rules 3.1 to 3.3).
- [ ] Decide per entity whether it keeps its old entity id. It does **not** when its state class
      is dropped, its unit changes to one that cannot be converted, or its meaning changes
      (uptime in seconds becomes a boot time).
- [ ] Write the old firmware's messages (discovery topics and payloads, one state per topic) into
      a `--messages` file for `hakit_contract.replay`: the rehearsal needs them.

## 2. Firmware

- [ ] `platformio.ini`, `platformio_override.ini.example` and `.gitignore` from `templates/`, with
      exact version pins. `python <kit>/tools/check_secrets.py .` is clean.
- [ ] Settings by the names of INTERFACES §2.1, checked with `HAKIT_REQUIRE_STRING` /
      `HAKIT_REQUIRE_NONZERO`. The broker login is the slug (rule 10.8).
- [ ] `lib/defs/def.h` with the identity macros and `HAKIT_CHECK_IDS();`.
- [ ] Discovery from the kit macros, in a header that one translation unit includes.
- [ ] `lib/defs/migration_ids.h`: one `HA_OID_<key>` line per entity that keeps its id. These
      lines are permanent (experiment e9). A customised id of one installation goes into the
      git-ignored override file the same way.
- [ ] Logic in `lib/` on the kit ports, `src/main.cpp` as board glue.
- [ ] Class M: `MqttLink`, with every non-idempotent command topic in `clearOnConnect` (rule 5.2;
      a cover: `cover/set` and `cover/position/set`).
- [ ] Battery devices: on a wake that has **just published** the discovery, wait 1 s before the
      state (rule 6.10, experiment b4). No pause on ordinary wakes.
- [ ] Native tests of layers 1 and 2 on the kit fakes, including the golden test that writes
      `contract/discovery.json`.
- [ ] A native test asserts the firmware's real JSON state document, the whole string, with the
      keys and value forms of the `state_samples` in `contract/expected.yaml`, as
      `test/test_scenario_mains` does for the example. The contract tests see only the
      hand-written samples, never the firmware's output.
- [ ] `contract/` folder: `expected.yaml`, `test_contract.py`, `pytest.ini`; the lint is clean or
      every exception has a waiver with a reason.
- [ ] `.github/workflows/ci.yml` from `templates/ci.yml`.
- [ ] README from `templates/README.template.md`, with the entity table; topics and the layer-4 list in
      `docs/` (rule 11.8); version 2.0.0; a
      "Contract / migration" section in `CHANGELOG.md`.

## 3. Home Assistant switch-over

The sequence below is what the experiments (group e) proved. **Rehearse it once on a copy of
the real configuration in the testbed (`testbed/README.md`) before the first real device**, and
again for a device whose entities differ in kind from those already migrated.

- [ ] **1. Record and back up.** The lists of §1 are complete; take a full Home Assistant backup.
- [ ] **2. Build** the new firmware with its `HA_OID_<key>` overrides; the contract test asserts
      the resulting entity ids.
- [ ] **3. Silence the old firmware.** The device is powered off or in the middle of being
      flashed. An old firmware announces itself again on every broker reconnect and whenever
      Home Assistant publishes `online` (a restart, a reload of the MQTT integration). If that
      happens after the removal, the old device comes back and the new entities get `_2`. The
      same happens when an OTA update fails after the removal and the old firmware boots again.
- [ ] **4. Remove the old device.** Delete it in Home Assistant (Settings > Devices & services >
      MQTT > the device > Delete), which also clears its retained discovery topics; or publish an
      empty retained payload to each old discovery topic while Home Assistant is running and
      connected to the broker. **Never publish `migrate_discovery`.**
- [ ] **5. Verify the entity registry** (Settings > Entities, with disabled entities shown): the
      old entities are gone, no greyed-out leftovers, before the new firmware starts.
- [ ] **6. Start the new firmware.** Check every entity id against `expected.yaml`: no `_2`.
- [ ] **7. If a `_2` appeared:** make sure the old device is really removed, then rename
      `<id>_2` to `<id>` in the entity settings. What was recorded in between stays under `_2`.
- [ ] **8. Check history and statistics** of two migrated entities (history graph; Developer
      tools > Statistics): one continuous line, no issue listed.
- [ ] **9. Re-apply the user's settings** recorded in §1: they belonged to the old unique ids.
      Enable again every diagnostic entity that was enabled before (RSSI is announced disabled;
      until it is enabled nothing is recorded). Give the device its area and name again.
- [ ] **10. Clean up.** Clear every old retained topic recorded in §1. Update automations,
      scripts and dashboards that used old topics, device ids, uptime as seconds, or buttons as
      binary sensors (rule 13).

Way back: delete the new device, start the old firmware. The old entries return with their ids,
and history and statistics continue.

## 4. Hardware checks (layer 4)

- [ ] Serial flash; the boot log shows version and restart reason (a device without serial: its
      debug topics).
- [ ] Discovery retained once; `online` retained; all states within 10 s; nothing unexpected
      retained under the slug.
- [ ] Every command topic: valid, invalid and repeated retained delivery.
- [ ] A retained command published by hand to a non-idempotent topic (for a cover: `OPEN`, and a position) moves
      nothing after a reconnect, and the topic is empty afterwards.
- [ ] Broker stopped for 10 minutes: no restart loop, actuators and buttons work locally, clean
      recovery.
- [ ] WiFi off for 5 minutes: the same. Home Assistant restart: entities return without a device
      restart.
- [ ] Power cut at idle and in the middle of an action: `offline` appears, the state after boot
      is sane, settings are intact. With `FlashStorage`: a power cut during a save leaves the
      previous value.
- [ ] OTA round trip with `--host_port=41000` (the same version, then the next); a wrong password
      is refused; OTA is refused while something moves.
- [ ] Mains device: a deliberately crashing build reaches safe mode and is replaced by OTA. On
      ESP8266 crash it with `abort()` and a failed `new`, and check that
      `nm firmware.elf` shows `T custom_crash_callback` (INTERFACES 3.14).
- [ ] Battery device: awake time and wake success rate over at least 50 cycles, not worse than
      the recorded baseline; low-battery cut-off tested from a bench supply.
- [ ] 24-hour soak: heap flat, reconnect count explained, no `unavailable` gaps in Home Assistant.

## 5. Release

- [ ] CI green on the commit.
- [ ] Annotated tag; no binaries attached (rule 10.9).
- [ ] The changelog's migration notes match what was actually done.
