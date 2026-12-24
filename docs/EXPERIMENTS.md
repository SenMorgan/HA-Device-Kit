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

Result on 2026-12-24: `77 passed` on each version, no warnings.

## Verdicts

| # | Claim | Rule | Verdict | Tests |
|---|---|---|---|---|
| a | Only `dev`, `o`, `cmps`, `avty_t`, `stat_t` may be in the root; any other root key, `~` included, invalidates the whole message | 6.2 | **PARTLY** | `test_a1_*`, `test_a1b_*`, `test_a2_*` |
| a3 | An unknown key inside a component is tolerated | 6.2 | **TRUE** | `test_a3_*`, `test_a3b_*`, `test_a3c_*` |
| a4 | A button (and an event, a cover) coexists with the root `stat_t` | 6.4 | **TRUE** | `test_a4_*`, `test_a4b_*` |
| a5 | A switch without its own `stat_t` inherits the shared JSON topic | 6.4 | **TRUE** | `test_a5_*` |
| b | A change of any discovery field, even the version, makes every `exp_aft` sensor unavailable until the next state | 6.10 | **TRUE** | `test_b0_*` … `test_b3_*` |
| b4 | Discovery immediately followed by the state leaves the value | 6.10 | **TRUE** for an update; **at risk** for the very first discovery | `test_b4_*`, `test_b4b_*`, `test_b5_*` |
| c | Uptime sent as seconds with `dev_cla: uptime` shows the boot time, no clock on the device | 8.2 | **TRUE** | `test_c1_*` … `test_c3_*`, `test_c7_*` |
| c4 | Home Assistant names the uptime entity without `name` | 3.7 | **TRUE** ("Uptime") | `test_c4_*` |
| c5 | A `null` uptime gives `unknown` | 4.2 | **FALSE** (previous value kept, warning logged) | `test_c5_*`, `test_c6_*` |
| d | `null` in the JSON state gives `unknown` for that entity only | 4.2 | **TRUE** | `test_d1_*` … `test_d3_*` |
| d4 | A missing key keeps the previous value | 4.2 | **TRUE**, and worse: it also keeps it from expiring | `test_d4_*`, `test_d4b_*` |
| e1 | Remove the old device, announce new `uniq_id`s with `def_ent_id` = old entity id: id, history and statistics continue | 12.1 | **TRUE** | `test_e1_*`, `test_e1b_*`, `test_e4_*`, `test_e7_*` |
| e2 | Without the removal the new entity gets `_2` | 12.1 | **TRUE** | `test_e2_*`, `test_e2b_*`, `test_e2c_*` |
| e3 | A customised entity id can be renamed back onto its history | 12.1 | **PARTLY** (works, but leaves a gap) | `test_e3_*`, `test_e3b_*`, `test_e3c_*` |
| e5 | `migrate_discovery` with unchanged `uniq_id`s keeps the registry entry | 12.1 | **TRUE**; a **trap** with new `uniq_id`s | `test_e5_*` … `test_e5e_*` |
| e6 | A changed unit under a reused entity id is harmless | 12.1 | **PARTLY** | `test_e6_*` … `test_e6d_*` |
| e7 | Deleting the device in Home Assistant clears the retained discovery topic | 12.2 | **TRUE** | `test_e7_*`, `test_e7b_*` |
| e8 | Going back to the old firmware works | 12 | **TRUE** | `test_e8_*` |
| e9 | `def_ent_id` counts only at first creation | 3.5 | **TRUE** | `test_e9_*` |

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
- The very first discovery of a device followed at once by a state (`test_b4b`): in the harness
  the value is taken. But at that moment Home Assistant has not yet sent SUBSCRIBE for the new
  state topic to the broker (observed: no subscribe call; the client debounces subscriptions).
  On a real broker a QoS 0, non-retained state published right after the first discovery is
  therefore not delivered. *The lost message itself was not run against a broker; it is
  inferred from the observed missing SUBSCRIBE.*
- **Consequences:** rule 6.10 stands. Class M is covered by the 10 s delay between discovery
  and states. Class B: after a *changed* discovery the state in the same wake-up is safe; after
  the *first-ever* discovery (new device, or its entities were deleted in Home Assistant) the
  values may appear only at the next wake-up. No extra sleep is needed in the firmware.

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

File: `contract/experiments/test_exp_e_migration.py`, helpers in `exp_recorder.py`. Every test
records three values with the old device, compiles their 5-minute statistics, switches over,
records two values with the new device and compiles again. "History" is the recorder's state
table, "statistics" the long-term statistics, "issues" what Developer tools > Statistics lists
(`validate_statistics`).

How Home Assistant keys things, as the tests show it:

- History and statistics belong to the **entity id**. Removing an entity deletes nothing in
  the recorder (`test_e1`).
- The entity registry entry (name, icon, area, labels, enabled/hidden) belongs to the
  **unique id**. A removed entry is kept as "deleted" and restored when the same unique id
  comes back (`test_e8`, `test_e5e`).
- A free entity id is given to the first entity that asks for it through `def_ent_id`. A
  deleted entry does not reserve its id (`test_e1`). A taken id gives `_2` (`test_e2`).
- `def_ent_id` is used only when the registry entry is created (`test_e9`).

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
| `migrate_discovery` on legacy topics, then the device payload with the **same** `uniq_id` | Registry entry kept (same internal id, customised entity id, name); the final empty payload on the old topic is answered with a harmless "conflicting discovery message" warning | `test_e5` |
| Device **already on device-based discovery**: `{"migrate_discovery": true}` on the old device topic, new device topic and new `dev.ids` with the **same** `uniq_id`, then empty old topic | Registry entry kept and moved to the new device; the old device disappears | `test_e5b` |
| `migrate_discovery`, then **new** `uniq_id`s | Trap: the empty payload now only unloads the old entities. Their registry entries and the old device stay and hold the ids; the new entities get `_2` | `test_e5c` |
| Same `uniq_id` on a second topic without the flag, old still present | New component ignored: `ID … is already used by …` | `test_e5d` |
| Same `uniq_id` after removal, no flag | Deleted entry restored (name), but the entity id comes from the new `def_ent_id`, a customised id is not restored | `test_e5e` |
| Reused id, meaning changed: uptime seconds (`duration`, `measurement`) to boot time (`uptime`) | No issue, no log. Old statistics rows end; the history of the id mixes numbers and timestamps | `test_e6` |
| Reused id, unit not convertible (`ppm` to `µg/m³`) | Statistics stop, issue `units_changed`, warning in the log | `test_e6b` |
| Reused id, unit of the same device class (`Pa` to `hPa`) | Statistics continue, converted; no issue | `test_e6c` |
| Reused id, state class dropped | Statistics stop, issue `state_class_removed` | `test_e6d` |
| Back to the old firmware: remove the new device, old one announces again | Old registry entry restored with its id; history continues under the same id | `test_e8` |
| A later release drops the `def_ent_id` override | Entity keeps its id, also after a reload of MQTT with the retained config replayed | `test_e9` |

### The sequence for a migration

For one device, in this order:

1. **Record** from Home Assistant: every entity id, unique id, unit, device class, state class,
   and every setting the user changed (customised entity ids, names, icons, areas, labels,
   disabled or hidden entities). Record the old discovery topics. Take a full backup.
2. **Build** the new firmware so that every entity that should keep its history announces its
   old object id as `def_ent_id` (`HA_OID_<key>`). A customised id is given the same way, from
   the git-ignored override file. Give **no** override to an entity whose state class is
   dropped, whose unit changes to one that cannot be converted, or whose meaning changes
   (uptime seconds to boot time): let it start under its new default id. The contract test
   asserts the resulting ids.
3. **Remove the old device first.** Either delete it in Home Assistant (Settings > Devices &
   services > MQTT > the device > Delete), which also clears its retained discovery topics, or
   publish an empty retained payload to each old discovery topic. Never publish
   `migrate_discovery`.
4. **Check** that the old entities are gone from Settings > Entities (no greyed-out leftovers)
   and that the old firmware has not announced itself again. An old firmware may announce
   on its next broker connect, so do steps 3 to 5 without a pause, or with the device powered off.
5. **Start the new firmware** (power it, or finish the OTA upload now). Check every entity id
   against `expected.yaml`: no `_2` anywhere.
6. If a `_2` appeared: make sure the old device is really removed, then rename `<id>_2` to
   `<id>` in the entity settings. What was recorded in between stays behind under `_2`.
7. **Check** the history graph and Developer tools > Statistics for two migrated entities: one
   continuous line, no issue listed.
8. **Re-apply** the user settings recorded in step 1 (they belong to the old unique ids), and
   assign the new device to its area.
9. Clear the old retained state topics, then update automations, scripts and dashboards.

Way back, if needed: delete the new device, start the old firmware; the old entries come back
with their ids and the history continues.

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
