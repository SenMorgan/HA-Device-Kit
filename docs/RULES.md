# Rules for home-made Home Assistant devices

Version of 2026-12-25.

Based on five independent analyses: the source code and documentation of Home Assistant 2026.12.3, the choice of platform, a code audit of the existing projects, and engineering practice. The draft marked with "(verify)" every conclusion that came from reading Home Assistant's source and had not been confirmed by a run. All of them have since been run against Home Assistant 2026.12.2 and 2026.12.3; each one now reads "(verified: EXPERIMENTS.md #x)" or carries the corrected statement with the same reference. The tests stay in the contract-test layer (rule 11.3, layer 3).

The words "must" and "should" carry different weight: the first is checked by tests or review, the second may be broken with a stated reason.

## 1. Device classes

| Class | What it is | Examples |
|---|---|---|
| **M**, mains | mains powered, always connected | a sensor station, a blind, a clock |
| **B**, battery | sleeps, wakes up on a timer | a battery thermometer |
| **E**, event | sleeps, wakes up on an event | a doorbell |
| **ESPHome** | a standard device without logic of its own | a relay, a lamp |

The main constraint of class B: nothing may lengthen the time awake.

## 2. Platform

1. Own firmware on PlatformIO and MQTT remains the base wherever the value is in the device's own logic.
2. A standard device (relay, button, off-the-shelf sensor) is built on ESPHome. Only rules 3.1, 8 and 10 apply to it.
3. No new device is designed on ESP8266: the last release of its core was in 2023. ESP32-C3 is the default. Existing ESP8266 devices stay on frozen versions.
4. MQTT client on ESP8266: **PubSubClient3** with an exact version. The author of the original PubSubClient declared it unmaintained. For devices where the loop must not block (the clock), the non-blocking espMqttClient is used.
5. Minimum Home Assistant version: **2026.12.2**. Reasons: the `uptime` device class (2026.5), the shared `qos` in the root (2026.5.2), the fix for components skipped when two discovery messages arrive in a row (2026.12.2).

## 3. Names and identifiers

1. The repository name, and the folder of a new project, is in Title-Case with hyphens; abbreviations stay in capitals: `Air-Quality-Station`, `Nixie-Clock-IV18`, `HA-Device-Kit`. `<slug>` is the same name in lower case (kebab-case): the host name and the topic root. Example: `air-quality-station`.
2. `<device_id>` is the same slug in snake_case: `air_quality_station`. It is used in the discovery topic, `ids`, `uniq_id` and `def_ent_id`.
3. `<key>` in snake_case names the quantity, not the chip: `water_temperature`, not `ds18b20`.
4. `uniq_id` = `<device_id>_<key>`, the component identifier in `cmps` = `<key>`. Both are frozen after a release and pinned by a test.
5. `def_ent_id` = `<platform>.<device_id>_<key>`. The single main entity of a device (`"name": null`, item 7) is `<platform>.<device_id>` instead, as Home Assistant itself would name it: `cover.smart_blinds`; define `HA_OID_<key>` as `, HAKIT_DEVICE_ID` and list the key in `migrated_object_ids`. It takes effect when the entity is first added, and again whenever a deleted registry entry is restored; while the entry exists it is ignored (EXPERIMENTS.md #e9). An override that keeps an old `entity_id` therefore stays in the firmware permanently.
6. MQTT client id = `<slug>`. If there are several devices of one type, an instance suffix set in the local settings is appended to the slug and the device_id: `smart-blinds-bedroom`.
7. The entity name does not repeat the device name. If the name of the device class fits (`temperature`), `name` is not set (verified for uptime: EXPERIMENTS.md #c4). `"name": null` is only for the single main entity of a device (a light, a blind).

## 4. Topics and values

1. Root `<slug>/`, no leading `/`, everything in lower case.
2. **All read-only values go into one JSON document on `<slug>/state`**, QoS 0, not retained.
   - Flat keys equal to `<key>`. Numbers as numbers, without units.
   - Every key is present in every message. (A missing key keeps the stale value and keeps it from expiring: EXPERIMENTS.md #d4.)
   - A failed or not yet ready measurement is `null`; in Home Assistant this is "unknown" (verified: EXPERIMENTS.md #d). A stale number is never sent.
3. Every controllable thing: command `<slug>/<name>/set`, state `<slug>/<name>/state` (retained). The state is published on every change and after every command, including a rejected one.
4. Values: a switch is `ON`/`OFF`, a number is a number, a selection is the option string. A light without brightness is `ON`/`OFF`; with brightness it uses `schema: json`, `{"state":"ON","brightness":n}`.
5. Cover:
   - `<slug>/cover/set`: `OPEN`, `CLOSE`, `STOP`
   - `<slug>/cover/position/set`: 0–100, 100 = open
   - `<slug>/cover/position` (retained) and `<slug>/cover/state` (retained): `opening`, `closing`, `stopped`
   - the position is published **before** `stopped`, and during movement at most once per second
6. Buttons on the enclosure and the doorbell are `event` entities: `<slug>/<name>/event`, not retained. A button sends `{"event_type":"press"}`; an event with the device class `doorbell` sends `{"event_type":"ring"}`, which Home Assistant requires from 2027.4 on. `binary_sensor` is only for things that really have two states.
7. Settings are `number`/`select`/`switch` entities with the `config` category. Actions (restart, calibration) are `button` entities.
8. An invalid command is ignored and the current state is published again. A value outside the range is rejected, not clamped.
9. The MQTT handler only records the intent. Actions are carried out by the main loop.

## 5. Retain and commands

1. Only discovery, availability and the states of controllable things are retained.
2. Class M: commands are not retained. On connect the device first clears its topics of non-idempotent commands (an empty retained message), then subscribes. This way an `OPEN` command that somebody stored does not move the blinds on every reconnect. A cover has two such topics, `<slug>/cover/set` and `<slug>/cover/position/set`; both are cleared.
3. Class B: for a switch, light, number and select the discovery sets `"ret": true, "opt": true`. The stored command is the desired state. It is **not** cleared after it has been applied.
4. Button presses and movement are not retained on any device.
5. QoS 0 everywhere. Exception: the LWT with QoS 1.

## 6. Discovery

1. One retained message per device: `homeassistant/device/<device_id>/config`.
2. The root holds only `dev`, `o`, `cmps` and, where needed, `avty_t`, `stat_t`. Home Assistant rejects the whole message for `~` and for any entity-level or unknown key in the root; it does accept its own shared options there (`qos`, `encoding`, `cmd_t`, and the availability options `avty_mode` and `pl_avail`), which these rules do not use (EXPERIMENTS.md #a).
3. `o` = firmware name, version, repository address. `dev` = `ids`, `name`, `mf`, `mdl`, `sw`; `hw` and `sn` (the chip id, read on the device) should be present.
4. Every component that reads a state sets its own `val_tpl` or its own `stat_t`. Otherwise a switch or a number inherits the shared JSON topic (verified: EXPERIMENTS.md #a5).
5. `sa` (room) and `via_device` are not used. The room is assigned by the user in Home Assistant.
6. Measurements: `dev_cla`, `unit_of_meas`, `stat_cla: measurement`, `sug_dsp_prc`. Enumerations (restart reason, sensor status): `dev_cla: enum` with a fixed `ops` list.
7. Categories: `diagnostic` for RSSI, uptime, restart reason, sensor status, battery voltage; `config` for settings. `config` on a `sensor` is not allowed: Home Assistant rejects the component (verified: EXPERIMENTS.md #a3).
8. The message is streamed from flash with a length known in advance. On an incomplete write the socket is closed. The size is checked at build time.
9. Removing an entity: one release with the component `{"p":"<platform>"}`, in the next one it is dropped. If Home Assistant was off at that moment, the leftover is removed by hand.
10. A change of any discovery field, even the version, marks all sensors with `exp_aft` unavailable until the next state message (verified: EXPERIMENTS.md #b). Therefore the state is always published after discovery. A state sent in the same burst as a changed discovery is taken (EXPERIMENTS.md #b4); a state sent right after the very first discovery of a device is lost, because Home Assistant has not yet subscribed to the state topic at the broker; the values then appear with the next state message. Measured on a real broker: lost within 100 ms, and within 500 ms right after a start of Home Assistant; a pause of 1 s is safe (EXPERIMENTS.md #b4).

| When to send | M | B and E |
|---|---|---|
| discovery | on every connect to the broker | when the checksum has changed, and once a day |
| states | 10 s after discovery; after `online` on `homeassistant/status` with a random delay of 0–5 s | on every wake-up |
| subscription to `homeassistant/status` | yes | no |

## 7. Availability and freshness

1. Class M: `<slug>/availability`, retained. `online` after discovery on every connect, `offline` as the LWT and explicitly before a restart or OTA.
2. Classes B and E: **there is no availability topic**. During sleep the LWT would not fire, and one failure would leave `offline` forever. A failed device shows through `exp_aft`.
3. `exp_aft` is set on every `sensor` and `binary_sensor` and equals three times the longest interval. M: 900 s with a repeat every 5 minutes. B: 3 × the longest sleep + 60 s.
4. Only `sensor` and `binary_sensor` have `exp_aft`. A switch, number or light of a battery device has no sign of staleness in Home Assistant. This is written in the README.
5. `<slug>/state` is not stored on the broker. Consequence: after a restart of Home Assistant the sensors of a battery device may be unavailable for up to one sleep interval. This is not "fixed" by turning retain on.
6. Class M publishes the JSON when at least one value has moved beyond its threshold from the last value sent, and at least once every 5 minutes. A publish counts as done only when the write succeeded. `frc_upd` is not used.

## 8. Diagnostics

1. Must be present on every device with Wi-Fi: `rssi` (disabled by default in Home Assistant) and `restart_reason` (enum).
2. Class M: `uptime` with `dev_cla: uptime`. The device sends seconds, the template in Home Assistant computes the boot time, NTP is not needed (verified: EXPERIMENTS.md #c). The uptime value is always a number: `null` is not turned into "unknown" by this template (EXPERIMENTS.md #c5).
3. Class B: instead of uptime, `awake_ms` of the previous wake-up.
4. The firmware version goes into `dev.sw` and `o.sw`. An `update` entity is not added until the device can update itself.
5. Sensor failure: one restart, then operation without the sensor; its values are `null`, its status is a separate enum entity. Class B goes to sleep instead of restarting.

## 9. Reliability

1. **Blocking budget.** Connecting, DNS, socket writes, flash writes and OTA are not performed while an actuator is moving, nor at boot before the buttons on the enclosure have become operational.
2. Timeouts: TCP 2 s, MQTT response 3 s. Reconnects with a growing pause from 5 to 60 s.
3. Class B:
   - a failure counter in RTC memory lengthens the sleep when the network or the broker is unreachable;
   - the wait for retained commands ends on the echo of the device's own message, 2 s remain as the fallback limit;
   - the time awake is checked by a test.
4. Actuator position: "unknown" stays unknown until it is explicitly referenced to an end stop, and does not become known after an ordinary movement.
5. Storage: settings apart from frequently changing state; a version and a checksum; atomic writes into two slots; no write on every boot. State that changes during movement lives in RTC memory.
6. Data freshness is decided by a latch, not only by comparing times: otherwise a dead sensor looks alive once every 49.7 days.
7. Should have, for M: a safe mode. After several crashes in a row only Wi-Fi and OTA run.

## 10. Configuration, secrets, OTA

1. All secrets and personal values live only in the git-ignored `platformio_override.ini`. Tracked files contain no rooms, COM ports, sensor addresses or calibrations of a particular unit.
2. The secrets file holds personal values only. Everything needed for a reproducible build is in `platformio.ini`.
3. An empty mandatory setting stops the build with a clear error.
4. **No access point is used for configuration.** An access point can accept firmware without a password and keeps the device busy after a power cut.
5. Should have, for M: a second Wi-Fi network as a fallback (`WIFI_SSID_2`). It also makes moving between networks easier.
6. OTA only with a password, only when idle; before it starts, outputs are put into a safe state and the state is saved. The host port used for OTA is fixed and the same in all projects: `--host_port=41000` in `platformio.ini`. A fixed port can be named in a firewall rule. On ESPHome the encryption key is used instead of an OTA password: the password is declared deprecated there.
7. mDNS: on for M and E, off for B to save charge.
8. TLS is not used: the devices are expected in a trusted network of their own. Every device has its own broker login and password; the login equals `<slug>`. Where the broker supports it, each login is restricted to its own topics (ACL).
9. Built firmware images are not published: they contain passwords.

## 11. Project, tests, releases

1. The shared repository **`HA-Device-Kit`**: these rules (`docs/RULES.md`, in English), shared code and test fakes. Projects pull it in by tag.
   - Shared code: streamed discovery publishing, command parsing, the publish filter, the reconnect policy, the discovery schedule, storage with a checksum, the restart reason.
   - What stays in a project: the content of its discovery, drivers, actuator and battery logic.
2. Exact versions of the platform and of all libraries, including transitive ones.
3. Test layers:

| Layer | What it checks | Where |
|---|---|---|
| 1 | pure logic | `pio test -e native` |
| 2 | the whole firmware on fakes: clock, broker, flash, power loss | `pio test -e native` |
| 3 | contract: a real Home Assistant accepts the discovery and the states, the entities get the expected ids and values | pytest with Home Assistant core, CI |
| 4 | hardware: OTA, sensor failure, broker stop, Home Assistant restart | a checklist in `docs/development.md` |

4. There are no ESP8266 simulators, so layer 2 takes the place of simulating the chip itself.
5. CI on GitHub Actions runs layers 1–3.
6. In every project: a README, `CLAUDE.md`, conventional commits, annotated tags `vX.Y.Z`. A change of the contract with Home Assistant is a major version.
7. Work on a project starts with `CLAUDE.md`: if it does not exist, it is written first, before any change to the code. The agent also reads the saved Claude memory of that project, if there is one. Claude works with the `superpowers` plugin: brainstorming before a new feature, a plan for work of several steps, a failing test before a change of behaviour, the cause before a fix, a check before saying "done". The owner's instructions, these rules and the `CLAUDE.md` of the project come before the plugin. Without the plugin the same steps are done by hand.
8. The README is short, about one screen or two, and follows `templates/README.template.md`: what the device is, what it can do, how to start it, its entities, its known issues. The picture, the known issues, the credits and the entities are optional: a section with nothing to say is left out. Everything longer is in `docs/`, and nothing is written in two places:

| Page | Content |
|---|---|
| `docs/hardware.md` | wiring, parts, photos, how the hardware works |
| `docs/settings.md` | every build-time setting, WiFi, updates, recovery, flash wear |
| `docs/home-assistant.md` | topics, payloads, availability, automations, upgrading from older versions |
| `docs/troubleshooting.md` | symptoms and what to do, known issues in detail |
| `docs/development.md` | tests, code layout, the checklist of layer 4 |

   A page a project does not need is left out; a large subject may get a page of its own. A danger to people or hardware is always in the README itself, before the step it belongs to.

## 12. Migration

1. `unique_id`s change to the new scheme once. To keep the history, the old device is removed **first** and the `def_ent_id` of each new entity equals the previous `entity_id`. The experiments on Home Assistant core confirmed this, long-term statistics included (EXPERIMENTS.md #e1); they ran on synthetic devices, so before the first real device the move is still rehearsed on a copy of the configuration. What the experiments added:
   - The overrides of the previous `entity_id`s stay in the firmware permanently: if they are dropped, the entities are silently renamed the next time the device is removed and announced again (EXPERIMENTS.md #e9).
   - The old device is removed only when the old firmware can no longer announce itself again (it does so on every broker reconnect and whenever Home Assistant comes online). If the old entity still exists, the new one gets the suffix `_2`; renaming it back afterwards works but leaves the values recorded in between behind (EXPERIMENTS.md #e2).
   - Automations tied to the device rather than to an entity (device triggers, conditions and actions) have to be created again: the internal registry ids change even when the `entity_id`s are kept.
   - An entity id customised by the user is given to the firmware as its `def_ent_id` from the git-ignored settings file; renaming after the fact leaves a gap (EXPERIMENTS.md #e3).
   - An entity whose state class is dropped, whose unit changes to one that cannot be converted, or whose meaning changes (uptime in seconds to boot time) does not reuse the old id (EXPERIMENTS.md #e6).
   - `migrate_discovery` must not be published: with new `unique_id`s it leaves the old entities registered (EXPERIMENTS.md #e5).
   - Names, icons and labels the user set on the old entities are not carried over and are applied again by hand; a diagnostic entity that the user had enabled comes back disabled and is enabled again. The area and name of the device are restored by Home Assistant only when `dev.ids` is unchanged; otherwise they are set again as well (EXPERIMENTS.md #e3c).
2. Order for each device: a copy of the Home Assistant configuration, record of the current entities, removal of the old device, the new firmware, a check of the entities, cleanup of the old retained topics, changes to the automations. The full sequence is in EXPERIMENTS.md, "The sequence for a migration".

## 13. What changes in Home Assistant

- Automations and manual YAML that read topics directly are rewritten to use entities.
- Where the previous `entity_id`s are kept, automations that use entities do not change. Automations, scripts and dashboards that refer to a device (`device_id:` or a 32-character registry id) are rebuilt on entities: those ids change.
- Uptime becomes the boot time, not a number of seconds.
- Buttons and the doorbell become events: the automation triggers change.
