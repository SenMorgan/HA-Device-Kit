# Experiments: what Home Assistant really does

The rule set (`RULES.md`) contained claims that came from reading Home Assistant's source.
Each of them was run here against real Home Assistant core code, and the tests stay in the
repository so that CI notices when a later Home Assistant behaves differently.

- Home Assistant versions: **2026.12.2** and **2026.12.3**. Every test gives the same result on both.
- Tests: `contract/experiments/` (77 tests). Payloads: `contract/experiments/payloads/`.
- Harness: `pytest-homeassistant` (the test package of Home Assistant core) with the real MQTT
  integration, entity and device registries, and the real recorder on an in-memory database.
  The paho client is mocked: messages are injected behind the broker. No broker, device or
  network is involved.

## How to run

```powershell
docker build -t hakit-contract:dev contract
docker run --rm -v "${PWD}:/work" -w /work hakit-contract:dev pytest contract/experiments -v

docker build --build-arg HA_VERSION=2026.12.2 -t hakit-contract:dev-2026.12.2 contract
docker run --rm -v "${PWD}:/work" -w /work hakit-contract:dev-2026.12.2 pytest contract/experiments -v
```

Result on 2026-12-24: `83 passed` on each version, no warnings.

## Verdicts

| # | Claim | Rule | Verdict | Tests |
|---|---|---|---|---|
| a | Only `dev`, `o`, `cmps`, `avty_t`, `stat_t` may be in the root; any other root key, `~` included, invalidates the whole message | 6.2 | **PARTLY** | `test_a1_*`, `test_a1b_*`, `test_a2_*` |
| a3 | An unknown key inside a component is tolerated | 6.2 | **TRUE** | `test_a3_*`, `test_a3b_*`, `test_a3c_*` |
| a4 | A button (and an event, a cover) coexists with the root `stat_t` | 6.4 | **TRUE** | `test_a4_*`, `test_a4b_*` |
| a5 | A switch without its own `stat_t` inherits the shared JSON topic | 6.4 | **TRUE** | `test_a5_*` |
| b | A change of any discovery field, even the version, makes every `exp_aft` sensor unavailable until the next state | 6.10 | **TRUE** | `test_b0_*` … `test_b3_*` |
| b4 | Discovery immediately followed by the state leaves the value | 6.10 | **TRUE** for an update. **FALSE** for the very first discovery: on a real Mosquitto the state is lost when it follows within 100 ms (Home Assistant running normally) or within 500 ms (Home Assistant just started); it was always taken from 200 ms and from 750 ms respectively. **1 s is safe in both cases.** | `test_b4_*`, `test_b4b_*`, `test_b5_*`; `testbed/probes/mosquitto_probe.py` |
| c | Uptime sent as seconds with `dev_cla: uptime` shows the boot time, no clock on the device | 8.2 | **TRUE** | `test_c1_*` … `test_c3_*`, `test_c7_*` |
| c4 | Home Assistant names the uptime entity without `name` | 3.7 | **TRUE** ("Uptime") | `test_c4_*` |
| c5 | A `null` uptime gives `unknown` | 4.2 | **FALSE** (previous value kept, warning logged) | `test_c5_*`, `test_c6_*` |
| d | `null` in the JSON state gives `unknown` for that entity only | 4.2 | **TRUE** | `test_d1_*` … `test_d3_*` |
| d4 | A missing key keeps the previous value | 4.2 | **TRUE**, and worse: it also keeps it from expiring | `test_d4_*`, `test_d4b_*` |
| e1 | Remove the old device, announce new `uniq_id`s with `def_ent_id` = old entity id: id, history and statistics (5-minute, hourly, sums) continue | 12.1 | **TRUE** | `test_e1_*`, `test_e1b_*`, `test_e1c_*`, `test_e1d_*`, `test_e4_*`, `test_e7_*` |
| e2 | Without the removal the new entity gets `_2` | 12.1 | **TRUE** | `test_e2_*`, `test_e2b_*`, `test_e2c_*` |
| e3 | A customised entity id can be renamed back onto its history | 12.1 | **PARTLY** (works, but leaves a gap) | `test_e3_*`, `test_e3b_*` |
| e3c | What the user had set comes back by itself | 12.1 | **PARTLY**: entity settings and a user-enabled diagnostic do not; the device's area and name do when `dev.ids` is unchanged | `test_e3c_*`, `test_e3d_*`, `test_e3e_*` |
| e5 | `migrate_discovery` with unchanged `uniq_id`s keeps the registry entry | 12.1 | **TRUE**; a **trap** with new `uniq_id`s | `test_e5_*` … `test_e5e_*` |
| e6 | A changed unit under a reused entity id is harmless | 12.1 | **PARTLY** | `test_e6_*` … `test_e6d_*` |
| e7 | Deleting the device in Home Assistant clears the retained discovery topic | 12.2 | **TRUE** | `test_e7_*`, `test_e7b_*` |
| e8 | Going back to the old firmware works | 12 | **TRUE** | `test_e8_*` |
| e9 | `def_ent_id` counts only at first creation | 3.5 | **PARTLY**: ignored while the registry entry exists, but applied again whenever a deleted entry is restored. The override must stay in the firmware for good | `test_e9_*`, `test_e9b_*`, `test_e9c_*` |

## a. Root keys of the device discovery payload

File: `contract/experiments/test_exp_a_root_keys.py`.

- Rejected as a whole, with the log line `Invalid MQTT device discovery payload for <id>, not a
  valid option at '<key>'`, no device and no entity created: `~`, `ret`, `exp_aft`, `val_tpl`,
  `name`, `uniq_id`, `json_attr_t`, `en`, `enc`, and any unknown key (`test_a1`).
- Accepted in the root besides `dev`, `o`, `cmps`, `avty_t`, `stat_t`: `qos`, `encoding`, `cmd_t`,
  `avty_mode`, `pl_avail`/`pl_not_avail`, `message_expiry_interval` (`test_a1b`). These are Home
  Assistant's "shared options", inherited by every component that does not set its own.
- So the claim is too broad in the letter, and right for everything the kit could emit by
  mistake. **Consequence:** none for the payload. The kit emits only the five keys and `lint`
  keeps rejecting everything else, which is stricter than Home Assistant.
- Inside a component, an unknown key is dropped silently and the entity is created (`test_a3`).
  A value that fails the platform schema (`ent_cat: config` on a sensor) drops only that
  component, with an error; its siblings are created (`test_a3b`). `{"p":"sensor"}` alone, the
  removal marker of rule 6.9, is valid and creates nothing (`test_a3c`).
- A button, an event and a cover are created and work although the root carries `stat_t`
  (`test_a4`, `test_a4b`). **Consequence:** `HA_BEGIN` keeps the root `stat_t`.
- A switch without its own `stat_t` reads the shared JSON topic: a bare `ON` there switches it,
  and that same `ON` makes every JSON sensor log a template error (`test_a5`). This is why rule
  6.4 exists.

## b. A changed discovery payload and `exp_aft`

File: `contract/experiments/test_exp_b_expiry_reset.py`.

- After the first discovery every sensor with `exp_aft` is `unavailable` until its first state;
  a switch is `unknown` (`test_b0`).
- Changing `dev.sw` and `o.sw` only: every `exp_aft` sensor becomes `unavailable` at once and
  stays so until the next state message; it does not heal by itself (`test_b1`). The `dev` and
  `o` blocks are part of every component's configuration, so a version bump touches them all.
- With `dev` and `o` untouched, a change inside one expiring component resets only that
  component (`test_b1b`); a change inside a component without `exp_aft` resets nothing
  (`test_b1c`). A switch keeps its state across a version bump (`test_b3`).
- An identical payload is ignored: no state changes, the expiry timer is not restarted
  (`test_b2`, `test_b2b`).
- A changed discovery and the state document delivered back to back, with no pause: the new
  value is taken, for class M and class B (`test_b4`, `test_b5`).
- The very first discovery of a device followed by a state (`test_b4b`): the value may be
  lost, depending on timing, in the harness too. The harness injects messages behind the broker and
  its mocked client never acknowledges a SUBSCRIBE, so it cannot say how long a device has to wait.
- **The same against a real broker** (`testbed/probes/mosquitto_probe.py`, Home Assistant
  2026.12.3 and eclipse-mosquitto 2.0.23 in the Docker testbed). A synthetic device publishes
  the discovery of a device Home Assistant has never seen (retained, QoS 0), for class M also
  `online`, and after a delay its state (QoS 0, not retained), all on one connection; 2.5 s
  later the entity state is read over the REST API. A new device per run.

  | Delay between discovery and state | Home Assistant running normally | Home Assistant just started (*) |
  |---|---|---|
  | 0, 50, 100 ms (and 10 ms after a start) | lost in all 6 runs per delay and class | lost in all 5 runs per delay and class |
  | 200, 300, 400 ms | taken in all 6 runs per delay and class | 200 and 300 ms: lost in every run (5, and 10) per class |
  | 500 ms | taken: 16 of 16 (B), 16 of 16 (M) | taken: 0 of 10 (B), 1 of 10 (M) |
  | 750 ms | taken: 6 of 6, 6 of 6 | taken: 5 of 5, 5 of 5 |
  | 1000 ms and more | taken in every run (26 B, 26 M) | taken in every run (20 B, 20 M) |

  (*) Two runs: the first right after the MQTT integration was added, the second right after a
  restart of the Home Assistant container; in both the probe kept announcing new devices every
  few seconds. Classes B and M behave alike: the availability message changes nothing.

  A lost state is not delivered later: the entity stays `unknown` until the device publishes
  again. Retained messages (the `online` message, retained control states) are not affected:
  the broker delivers them when the subscription arrives.

  *Code-read, not run, as the explanation:* Home Assistant subscribes to the state topic only
  after it has processed the discovery, and it collects subscriptions for
  `SUBSCRIBE_COOLDOWN` = 0.1 s before sending them. After its start (and after a reconnect to
  the broker) the wait is `INITIAL_SUBSCRIBE_COOLDOWN` = 0.5 s, and it stays so until the birth
  message has been published, which waits for 5 s without any discovery or subscription
  (`homeassistant/components/mqtt/client.py`). The measured limits, between 100 and 200 ms and
  between 500 and 750 ms, fit these two values.
- A **changed** discovery of a known device with the state in the same burst, against the real
  broker: taken in 26 of 26 runs (the subscription already exists).
- **Consequences:** rule 6.10 stands and is now a measured fact. Class M is covered by the 10 s
  between discovery and states. Class B: after a *changed* discovery (a new firmware version)
  the state in the same wake-up is safe. After the *first-ever* discovery (a new device, or one
  whose entities were deleted in Home Assistant, as in a migration) a state published in the
  same burst is lost, and the values appear only at the next wake-up. A device that must not
  wait that long pauses 1 s between a discovery it has published and the state; this costs one
  second of awake time on the wake-ups that publish discovery (once a day and after an update).
  `hakit_contract.replay` pauses 2 s (`--settle`).

**Test-method finding.** Home Assistant ignores a second message that carries the retain flag
on a topic for which it already received a retained one (`test_b6`). A broker forwards a live
publish to an existing subscriber with the flag cleared, even if the publisher set it. A test
that re-delivers a "retained" discovery payload with the flag set therefore tests nothing: the
update is silently dropped. `HaDevice.discover()` delivers without the flag; `replay=True`
exists for the start-up case only.

## c. Uptime

File: `contract/experiments/test_exp_c_uptime.py`. Template:
`{{ (now() - timedelta(seconds=value_json.uptime | int)).isoformat() }}` with `dev_cla: uptime`.

- 86 400 s at 2026-12-24 12:00:00 UTC gives the state `2026-12-23T12:00:00+00:00`, device class
  `uptime`, no unit (`test_c1`).
- The boot time does not move while it drifts by less than a minute: 3 s and 59 s of drift are
  suppressed, 61 s is taken (`test_c2`, `test_c2b`). No history spam from clock jitter.
- A reboot (uptime 12) gives a new boot time (`test_c3`). A float is accepted (`test_c7`).
- Without `name` the entity is called "<device> Uptime" (`test_c4`). **Consequence:** no
  `HA_NAME` on the uptime diagnostic.
- `"uptime":null` is **not** `unknown`: the `int` filter fails, Home Assistant logs
  `Template error: int got invalid input 'None'` and keeps the previous value (`test_c5`). A
  missing key keeps it silently (`test_c6`). **Consequence:** none for the kit, uptime is always
  a number; a project must never send `null` for it.

## d. JSON null

File: `contract/experiments/test_exp_d_null.py`.

- `null` for `temperature`, `restart_reason` (enum) or `rssi` makes exactly that entity
  `unknown`, without a log entry, also as the very first value (`test_d1`, `test_d1b`); the other
  entities keep their values (`test_d2`).
- A `null` counts as a message for expiry: the entity is `unknown`, not `unavailable`, until
  `exp_aft` after the last message (`test_d3`).
- A **missing key** keeps the previous value, logs a template warning, and restarts the expiry
  timer of that entity as well: a stale number never expires while the device keeps publishing
  (`test_d4`, `test_d4b`). This is the reason for "every key is in every message" (rule 4.2).
- A value outside `ops` of an enum is ignored with a warning (`test_d5`).
- Text where a number belongs (`"temperature":"abc"`) logs an error, keeps the old state, and
  the sensor turns `unavailable` at its next state write until a valid value arrives
  (`test_d6`). A non-JSON or empty state payload changes nothing and logs one template error
  per sensor (`test_d7`).
- **Consequence:** `HA_SENSOR` keeps the plain `{{ value_json.<key> }}` template.

## e. Migration to new unique ids

Files: `contract/experiments/test_exp_e_migration.py` and `test_exp_e2_review.py`, helpers in
`exp_recorder.py`. All of it ran on synthetic devices in a test instance: before the first real
device is migrated, the sequence below is rehearsed on a copy of the real configuration (the
Docker testbed). Every test
records three values with the old device, compiles their 5-minute statistics, switches over,
records two values with the new device and compiles again. "History" is the recorder's state
table, "statistics" the long-term statistics, "issues" what Developer tools > Statistics lists
(`validate_statistics`).

How Home Assistant keys things, as the tests show it:

- History and statistics belong to the **entity id**. Removing an entity deletes nothing in
  the recorder (`test_e1`).
- The entity registry entry (name, icon, the entity's own area, labels, enabled/hidden) belongs
  to the **unique id**. A removed entry is kept as "deleted" and restored when the same unique
  id comes back (`test_e8`, `test_e5e`). A new unique id starts from the discovery payload: an
  entity announced with `en: false` is disabled even if the old entity under that id was
  enabled by the user (`test_e3d`).
- The device registry entry (area, the name given by the user) belongs to the **device
  identifier** (`dev.ids`). It is also kept as "deleted" and restored when the same identifier
  is announced again; a new identifier starts empty (`test_e3e`). Device and entity registry
  ids (the 32-character hex ids used by UI-built device triggers, conditions and actions) are
  new in either case.
- A free entity id is given to the first entity that asks for it through `def_ent_id`. A
  deleted entry does not reserve its id (`test_e1`). A taken id gives `_2` (`test_e2`).
- `def_ent_id` is used when the registry entry is created **and whenever a deleted entry is
  restored**; while the entry exists it is ignored (`test_e9`, `test_e9b`, `test_e9c`). So an
  override is not a one-time migration aid: a release that drops it keeps the id only until
  the device is next removed and announced again (deleted in the UI, an empty payload, a
  rollback and return). Then the entity silently takes the default id, the recorder moves its
  history along, and everything that referred to the old id is broken. **The `HA_OID_<key>`
  overrides stay in the firmware permanently.**

### The cases

| Case | Result | Test |
|---|---|---|
| Old removed first (empty payload on the device topic), new `uniq_id`, `def_ent_id` = old id | New entity has the old id. History 20, 21, 22, 23, 24 under one id; five statistics rows without a gap; no issue; nothing logged | `test_e1` |
| Same, old device announced on legacy per-component topics, removed by an empty payload on each | Same result | `test_e4` |
| Same, old device deleted in Home Assistant instead | Home Assistant publishes an empty retained payload to the device topic (legacy: to each component topic); then the same result | `test_e7`, `test_e7b` |
| Between removal and the new device | The statistic id is flagged `no_state`; the flag disappears when the new entity exists | `test_e1b` |
| Old entity **still exists** | New entity becomes `<id>_2`; the old id keeps the old history, the new values go to `_2` | `test_e2` |
| Recovery A: remove the old device, rename `<id>_2` to `<id>` | The rename succeeds and new values continue the old history. The recorder refuses to merge (`Cannot migrate history …`, `Cannot rename statistic_id … already in use`): what was recorded as `_2` stays there as an orphan flagged `no_state` | `test_e2b` |
| Recovery B: remove old and new, let the device announce again | Same end state and the same two recorder messages; not better than A | `test_e2c` |
| Old id was **customised** by the user, new firmware uses the default `def_ent_id`, user renames afterwards | Works for the id and for everything recorded after the rename; the values recorded under the interim id stay orphaned, statistics have a gap of that length | `test_e3` |
| Old id was customised, new firmware announces it as `def_ent_id` | Seamless, like `test_e1` | `test_e3b` |
| Name, icon set by the user on the old entity | Not carried over to the new unique id | `test_e3c` |
| Old diagnostic (RSSI) was enabled and recording; the new one is announced with `en: false` and the old id | The new entity takes the id but is disabled by the integration: no state, nothing recorded until the owner enables it | `test_e3d` |
| Area and user-given name of the old **device** | Restored when the new payload uses the same `dev.ids`; not with a new identifier | `test_e3e` |
| Hourly long-term statistics across the switch (12 periods before, 12 after) | Two hourly rows under the old id, the first unchanged, no issue | `test_e1c` |
| A `total_increasing` sensor across the switch | The sum continues from the old entity's last value: 0, 10, 20, 30, 40; no issue | `test_e1d` |
| `migrate_discovery` on legacy topics, then the device payload with the **same** `uniq_id` | Registry entry kept (same internal id, customised entity id, name); the final empty payload on the old topic is answered with a harmless "conflicting discovery message" warning | `test_e5` |
| Device **already on device-based discovery**: `{"migrate_discovery": true}` on the old device topic, new device topic and new `dev.ids` with the **same** `uniq_id`, then empty old topic | Registry entry kept and moved to the new device; the old device disappears | `test_e5b` |
| `migrate_discovery`, then **new** `uniq_id`s | Trap: the empty payload now only unloads the old entities. Their registry entries and the old device stay and hold the ids; the new entities get `_2` | `test_e5c` |
| Same `uniq_id` on a second topic without the flag, old still present | New component ignored: `ID … is already used by …` | `test_e5d` |
| Same `uniq_id` after removal, no flag | Deleted entry restored (name), but the entity id comes from the new `def_ent_id`, a customised id is not restored | `test_e5e` |
| Reused id, meaning changed: uptime seconds (`duration`, `measurement`) to boot time (`uptime`) | No issue, no log. Old statistics rows end; the history of the id mixes numbers and timestamps | `test_e6` |
| Reused id, unit not convertible (`ppm` to `µg/m³`) | Statistics stop, issue `units_changed`, warning in the log | `test_e6b` |
| Reused id, unit of the same device class (`Pa` to `hPa`) | Statistics continue, converted; no issue | `test_e6c` |
| Reused id, state class dropped | Statistics stop, issue `state_class_removed` | `test_e6d` |
| Back to the old firmware: remove the new device, old one announces again | Old registry entry restored with its id; history and statistics continue under the same id, no issue | `test_e8` |
| A later release drops the `def_ent_id` override, the entry still exists | Entity keeps its id, also after a reload of MQTT with the retained config replayed | `test_e9` |
| The same, and later the device is removed and announced again | The restored entry takes the **default** id; the recorder moves the history to it; nothing is logged | `test_e9b` |
| Removed and announced again with the override still in place | The restored entry keeps the old id and its history | `test_e9c` |

### The sequence for a migration

The experiments ran on synthetic devices. **Rehearse the whole sequence once on a copy of the
real configuration (the Docker testbed) before the first real device.**

For one device, in this order:

1. **Record** from Home Assistant: every entity id, unique id, unit, device class, state class,
   and every setting the user changed (customised entity ids, names, icons, areas, labels,
   disabled, enabled or hidden entities; the device's area and name). Record the old discovery
   topics. **Search automations, scripts and dashboards for `device_id:` and for 32-character
   hex registry ids**: device and entity registry ids change even when the entity ids are
   kept, so device triggers, conditions and actions built in the UI break and must be rebuilt
   on entity ids. Take a full backup.
2. **Build** the new firmware so that every entity that should keep its history announces its
   old object id as `def_ent_id` (`HA_OID_<key>`). A customised id is given the same way, from
   the git-ignored override file. These overrides are **permanent**: they are applied again
   every time a deleted registry entry is restored, so they are never removed in a later
   release. Give **no** override to an entity whose state class is dropped, whose unit changes
   to one that cannot be converted, or whose meaning changes (uptime seconds to boot time): let
   it start under its new default id. The contract test asserts the resulting ids.
3. **Make sure the old firmware cannot announce itself any more**: the device is powered off,
   or it is in the middle of being flashed. An old firmware announces again on every broker
   reconnect **and** whenever Home Assistant publishes `online` to `homeassistant/status`
   (a restart of Home Assistant, a reload of the MQTT integration). If it does so after the
   removal, the old device is created again and the new entities get `_2`. The same happens
   when an OTA update fails after the removal and the old firmware boots again.
4. **Remove the old device.** Either delete it in Home Assistant (Settings > Devices &
   services > MQTT > the device > Delete), which also clears its retained discovery topics, or
   publish an empty retained payload to each old discovery topic. Never publish
   `migrate_discovery`. An empty payload published while Home Assistant is down or not
   connected to the broker is never seen by it: the broker deletes the topic, Home Assistant
   keeps the old entities.
5. **Verify in the entity registry** (Settings > Entities, with disabled entities shown) that
   the old entities are gone, no greyed-out leftovers, before the new firmware starts.
6. **Start the new firmware** (power it, or let the upload finish). Check every entity id
   against `expected.yaml`: no `_2` anywhere.
7. If a `_2` appeared: make sure the old device is really removed, then rename `<id>_2` to
   `<id>` in the entity settings. What was recorded in between stays behind under `_2`.
8. **Check** the history graph and Developer tools > Statistics for two migrated entities: one
   continuous line, no issue listed.
9. **Re-apply** the entity settings recorded in step 1 (they belong to the old unique ids).
   **Enable again every diagnostic entity that was enabled before** (RSSI is announced
   disabled by default; until it is enabled nothing is recorded). Assign the new device to its
   area and give it its name again, unless `dev.ids` is unchanged.
10. Clear the old retained state topics, then update automations, scripts and dashboards.

Way back, if needed: delete the new device, start the old firmware; the old entries come back
with their ids and history and statistics continue.

## What the firmware-side fakes do not model

The host tests of the firmware (`src/hakit/testing/`) run against `FakeBroker` and
`FakePubSubClient`. They are faithful for retained messages, wildcards, wills and message
order, and they are not a broker:

- **No keep-alive.** A device that silently disappears is noticed only when a test calls
  `broker.disconnect(session, false)` or when the same client id connects again. How long a
  real broker takes to publish the will (1.5 x keep-alive) can only be seen on hardware.
- **Session take-over publishes the old session's will.** Measured on eclipse-mosquitto 2.0.23
  with MQTT 3.1.1 clients (`testbed/probes/mosquitto_probe.py --broker-only`): a second client
  with the same client id makes the broker publish the first client's will; a clean DISCONNECT
  publishes none; a closed socket publishes it. `FakeBroker` does the same in all three cases.
  The new session publishes `online` afterwards, so the end state is `online`.
- **No access control.** A real broker drops a publish that its ACL forbids without telling the
  client. A test models this with `FakeBroker::denyPublish`.
- **A `true` from publish means different things.** With PubSubClient it means "written to the
  TCP stack". With a queueing client (espMqttClient, AsyncMqttClient) it means "accepted by the
  outbox": the message can still be lost if the connection dies before it is sent. A port for
  such a client reports the loss through its state, and the project publishes everything again
  on `Connected` and `StatesDue` (rule 7.6 holds in this weaker form).
- **`FakeSocket::availableForWrite()` is a number the test sets** (default 1072, the send
  buffer of the default lwIP variant on ESP8266). On Arduino-ESP32 2.0.17 `WiFiClient` only
  inherits `Print::availableForWrite()`, which always returns 0, so
  `PubSubClientPort::canPublishNow()` cannot be answered there and `publishIfIdle` does not
  compile without `HAKIT_ALLOW_BLOCKING_PUBLISH_IF_IDLE` (read in the core source; the compile
  error and its opt-out were seen in a build).
- **How the client fake follows the libraries** (*code-read in PubSubClient3 3.3.2 and
  PubSubClient 2.8.0, not run on hardware*):
  - 3.3.2 `publish()` writes header and topic to the socket and streams the payload through
    its buffer, so only 7 + topic must fit; 2.8.0 builds the whole packet in the buffer and
    refuses a longer one. The fake follows 3.3.2 unless `wholePacketMustFitBuffer` is set.
  - Both return false after a short socket write while still counting as connected, with part
    of the packet on the wire. The fake models this as a "half packet" after `failPublishes` /
    `failSubscribes`: any further packet on that connection is counted in
    `FakeBroker::violations` and lost. It does not model a partial write at byte level.
  - `connect()` while connected returns true and sends nothing; an incoming packet larger than
    the buffer is dropped without a callback (`droppedIncoming`).
  - 3.3.2 `write()` during a streamed publish appends to the buffer and sends it when it is
    full or at `endPublish()`; 2.8.0 writes every chunk to the socket at once and its
    `endPublish()` always returns 1.

## Environment findings

- `pip install pytest-homeassistant==<version>` alone is not a working environment:
  - without Home Assistant's own constraints file pip resolves newer transitive packages
    (`habluetooth` 10.0.1 instead of the pinned 7.2.1) and the fixtures fail;
  - the packages of the integrations (`aiohasupervisor` for the MQTT config flow, and others)
    are not dependencies of core and must be installed from the integration manifests.
  `contract/install_ha.sh <version>` does both and is what the Dockerfile and CI use.
- A pytest plugin must not import Home Assistant modules at import time: `pytest_homeassistant`
  has to be the first to import the recorder. `hakit_contract/ha.py` imports inside functions.
- The stock `mqtt_mock_entry` fixture leaves the client's one-second housekeeping timer
  running, and the default test configuration reads a `configuration.yaml`. The
  `ha_device_factory` fixture requests `mock_hass_config`, unloads MQTT and reports the mocked
  socket closed at teardown, so a project needs no configuration folder and tests end clean.
- `device_registry.async_get_device` and iterating `devices.values()` raise in this Home
  Assistant; `async_get_devices` and plain iteration are used instead.
