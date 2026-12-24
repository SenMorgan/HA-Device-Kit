"""Experiment (e): moving a device to new unique_ids without losing ids and history (rule 12.1).

Claim: remove the old device, then let the new firmware announce entities whose
def_ent_id equals the old entity_id; the new entities take the old ids and history and
long-term statistics continue.

Verdict: TRUE (e1, e4, e7), with conditions the other tests pin down. History and
statistics are keyed by entity_id, the entity registry is keyed by unique_id, and a
free entity_id is handed to whoever asks for it first. See docs/EXPERIMENTS.md.

Every test records three old values (20, 21, 22) at 12:00, 12:05 and 12:10, compiles
their 5-minute statistics, switches over at 12:15 and records two new values (23, 24).
"""

from __future__ import annotations

from typing import Any

from homeassistant.helpers import device_registry as dr, entity_registry as er

from exp_common import (
    AVAILABILITY_TOPIC, BASE_M, STATE_TOPIC, TEMP, TOPIC, UPTIME, dumps, problems, sample,
    with_cmp,
)
from exp_recorder import at, compile_statistics, history, means, numbers, statistics, statistics_issues

OLD_ID = "sensor.old_station_temperature"
OLD_UNIQUE_ID = "mqtt_sensor_old_temperature"
NEW_UNIQUE_ID = "exp_device_temperature"
CUSTOM_ID = "sensor.kitchen_temperature"
OLD_TOPIC = "homeassistant/device/old_station/config"
OLD_STATE_TOPIC = "old/station/temperature"
LEGACY_TOPIC = "homeassistant/sensor/old_station/temperature/config"
MIGRATE = '{"migrate_discovery": true}'

OLD_MEANS = [20.0, 20.967, 21.967]          # time-weighted 5-minute means of 20, 21, 22
NEW_MEANS = [22.9, 23.9]                    # 23 and 24, each period starting on the previous value


def old_device(**component: Any) -> dict[str, Any]:
    """The old firmware: device-based discovery, old unique_id, one topic per value."""
    config = {
        "p": "sensor", "uniq_id": OLD_UNIQUE_ID, "def_ent_id": OLD_ID, "stat_t": OLD_STATE_TOPIC,
        "dev_cla": "temperature", "unit_of_meas": "°C", "stat_cla": "measurement",
    }
    config.update(component)
    return {"dev": {"ids": "old_station", "name": "Old Station"}, "o": {"name": "old"},
            "cmps": {"temperature": config}}


# The same entity announced the legacy way; Home Assistant names it sensor.old_station_temperature.
LEGACY = {
    "name": "Temperature", "uniq_id": OLD_UNIQUE_ID, "stat_t": OLD_STATE_TOPIC,
    "dev_cla": "temperature", "unit_of_meas": "°C", "stat_cla": "measurement",
    "dev": {"ids": "old_station", "name": "Old Station"},
}


def new_device(object_id: str = OLD_ID, **component: Any) -> dict[str, Any]:
    """The new firmware (base_m.json) with the temperature def_ent_id overridden (HA_OID_)."""
    return with_cmp(BASE_M, "temperature", {"def_ent_id": object_id, **component})


async def old_phase(hass, freezer, factory, topic=OLD_TOPIC, payload=None, rename_to=None):
    await at(hass, freezer, "12:00:01")
    old = await factory(topic, dumps(payload or old_device()))
    if rename_to:
        er.async_get(hass).async_update_entity(OLD_ID, new_entity_id=rename_to, name="Kitchen")
        await hass.async_block_till_done()
    for clock, value in (("12:00:10", "20"), ("12:05:10", "21"), ("12:10:10", "22")):
        await at(hass, freezer, clock)
        await old.publish(OLD_STATE_TOPIC, value)
    await at(hass, freezer, "12:15:01")
    await compile_statistics(hass, "12:00:00", "12:05:00", "12:10:00")
    return old


async def new_phase(hass, freezer, factory, payload):
    await at(hass, freezer, "12:15:20")
    new = await factory(TOPIC, dumps(payload))
    await new.publish(AVAILABILITY_TOPIC, "online")
    for clock, value in (("12:15:30", 23.0), ("12:20:30", 24.0)):
        await at(hass, freezer, clock)
        await new.publish(STATE_TOPIC, sample(temperature=value))
    await at(hass, freezer, "12:25:01")
    await compile_statistics(hass, "12:15:00", "12:20:00")
    return new


def entry(hass, entity_id):
    return er.async_get(hass).async_get(entity_id)


def devices(hass) -> set[str]:
    return {device.name for device in dr.async_get(hass).devices}


async def assert_continuous(hass, entity_id: str) -> None:
    """Old and new values under one id, statistics without a gap and without an issue."""
    assert numbers(await history(hass, entity_id)) == [20, 21, 22, 23, 24]
    assert means(await statistics(hass, entity_id)) == OLD_MEANS + NEW_MEANS
    assert await statistics_issues(hass) == {}


# --------------------------------------------------------------------------- the sequence


async def test_e1_remove_then_new_ids_keeps_entity_id_history_and_statistics(
    recorder_mock, hass, freezer, ha_device_factory, caplog
):
    old = await old_phase(hass, freezer, ha_device_factory)
    rows_before = len(await statistics(hass, OLD_ID))

    await at(hass, freezer, "12:15:10")
    await old.remove()
    assert entry(hass, OLD_ID) is None
    assert devices(hass) == set()
    # Removal deletes nothing in the recorder.
    assert numbers(await history(hass, OLD_ID)) == [20, 21, 22]
    assert len(await statistics(hass, OLD_ID)) == rows_before == 3

    new = await new_phase(hass, freezer, ha_device_factory, new_device())

    assert OLD_ID in new.entity_ids()
    assert TEMP not in new.entity_ids()
    assert not any(entity_id.endswith("_2") for entity_id in new.entity_ids())
    assert new.unique_id(OLD_ID) == NEW_UNIQUE_ID
    await assert_continuous(hass, OLD_ID)
    assert problems(caplog) == []


async def test_e1b_between_removal_and_the_new_device_the_statistic_is_only_flagged_stale(
    recorder_mock, hass, freezer, ha_device_factory
):
    old = await old_phase(hass, freezer, ha_device_factory)
    await old.remove()
    assert await statistics_issues(hass) == {OLD_ID: ["no_state"]}
    await new_phase(hass, freezer, ha_device_factory, new_device())
    assert await statistics_issues(hass) == {}


async def test_e2_without_removal_the_new_entity_gets_suffix_2(
    recorder_mock, hass, freezer, ha_device_factory
):
    await old_phase(hass, freezer, ha_device_factory)
    new = await new_phase(hass, freezer, ha_device_factory, new_device())

    assert OLD_ID + "_2" in new.entity_ids()
    assert entry(hass, OLD_ID).unique_id == OLD_UNIQUE_ID
    assert numbers(await history(hass, OLD_ID)) == [20, 21, 22]
    assert numbers(await history(hass, OLD_ID + "_2")) == [23, 24]


async def test_e2b_recovery_by_renaming_works_but_orphans_what_was_recorded_as_2(
    recorder_mock, hass, freezer, ha_device_factory, caplog
):
    """After the wrong order: remove the old device, rename <id>_2 to <id>.

    The registry accepts the rename and new values continue the old history, but the
    recorder refuses to merge: what was recorded under <id>_2 stays under <id>_2.
    """
    old = await old_phase(hass, freezer, ha_device_factory)
    new = await new_phase(hass, freezer, ha_device_factory, new_device())
    await old.remove()
    caplog.clear()

    er.async_get(hass).async_update_entity(OLD_ID + "_2", new_entity_id=OLD_ID)
    await hass.async_block_till_done()
    await at(hass, freezer, "12:25:30")
    await new.publish(STATE_TOPIC, sample(temperature=25.0))
    await at(hass, freezer, "12:30:01")
    await compile_statistics(hass, "12:25:00")

    assert entry(hass, OLD_ID).unique_id == NEW_UNIQUE_ID
    log = "\n".join(problems(caplog))
    assert "Cannot migrate history for entity_id `sensor.old_station_temperature_2`" in log
    assert "Cannot rename statistic_id `sensor.old_station_temperature_2`" in log
    main = numbers(await history(hass, OLD_ID))
    assert main[:3] == [20, 21, 22] and main[-1] == 25 and 23 not in main
    assert numbers(await history(hass, OLD_ID + "_2")) == [23, 24]
    assert len(await statistics(hass, OLD_ID + "_2")) == 2
    assert await statistics_issues(hass) == {OLD_ID + "_2": ["no_state"]}


async def test_e2c_recovery_by_removing_both_and_announcing_again(
    recorder_mock, hass, freezer, ha_device_factory, caplog
):
    """The other way out: remove old and new, let the device announce again (restart it).

    Same result as the rename: Home Assistant restores the deleted entry as <id>_2 and
    moves it to def_ent_id, and the recorder refuses that move in the same way.
    """
    old = await old_phase(hass, freezer, ha_device_factory)
    new = await new_phase(hass, freezer, ha_device_factory, new_device())
    await old.remove()
    await new.remove()
    caplog.clear()

    await new.discover()
    await new.publish(AVAILABILITY_TOPIC, "online")
    await at(hass, freezer, "12:25:30")
    await new.publish(STATE_TOPIC, sample(temperature=25.0))

    assert OLD_ID in new.entity_ids()
    assert OLD_ID + "_2" not in new.entity_ids()
    # 24 is the last value before the removal, restored into the re-created entity
    assert numbers(await history(hass, OLD_ID)) == [20, 21, 22, 24, 25]
    assert numbers(await history(hass, OLD_ID + "_2")) == [23, 24]      # orphaned as well
    assert "Cannot migrate history for entity_id `sensor.old_station_temperature_2`" in "\n".join(problems(caplog))


# --------------------------------------------------------------------------- customised ids


async def test_e3_customised_id_is_not_restored_but_can_be_renamed_back(
    recorder_mock, hass, freezer, ha_device_factory, caplog
):
    """PARTLY: the rename reconnects the id to its old history, minus the interim values."""
    old = await old_phase(hass, freezer, ha_device_factory, rename_to=CUSTOM_ID)
    await at(hass, freezer, "12:15:10")
    await old.remove()

    new = await new_phase(hass, freezer, ha_device_factory, BASE_M)     # default def_ent_id
    assert TEMP in new.entity_ids()
    assert CUSTOM_ID not in new.entity_ids()
    caplog.clear()

    er.async_get(hass).async_update_entity(TEMP, new_entity_id=CUSTOM_ID)
    await hass.async_block_till_done()
    await at(hass, freezer, "12:25:30")
    await new.publish(STATE_TOPIC, sample(temperature=25.0))
    await at(hass, freezer, "12:30:01")
    await compile_statistics(hass, "12:25:00")

    main = numbers(await history(hass, CUSTOM_ID))
    assert main[:3] == [20, 21, 22] and main[-1] == 25 and 23 not in main
    assert len(await statistics(hass, CUSTOM_ID)) == 3 + 1               # 12:15 and 12:20 are missing
    assert numbers(await history(hass, TEMP)) == [23, 24]                # orphaned interim values
    assert "Cannot migrate history" in "\n".join(problems(caplog))


async def test_e3b_customised_id_as_def_ent_id_is_seamless(
    recorder_mock, hass, freezer, ha_device_factory, caplog
):
    """The clean way: the customised object id goes into the build as HA_OID_<key>."""
    old = await old_phase(hass, freezer, ha_device_factory, rename_to=CUSTOM_ID)
    await at(hass, freezer, "12:15:10")
    await old.remove()
    new = await new_phase(hass, freezer, ha_device_factory, new_device(CUSTOM_ID))
    assert CUSTOM_ID in new.entity_ids()
    await assert_continuous(hass, CUSTOM_ID)
    assert problems(caplog) == []


async def test_e3c_user_settings_of_the_old_entity_do_not_carry_over(
    recorder_mock, hass, freezer, ha_device_factory
):
    """The settings of an ENTITY (name, icon, its own area, labels) belong to the registry entry
    of the old unique_id. The area and name of the DEVICE are another matter: test_e3e."""
    old = await old_phase(hass, freezer, ha_device_factory)
    er.async_get(hass).async_update_entity(OLD_ID, name="My temperature", icon="mdi:fire")
    await old.remove()
    await new_phase(hass, freezer, ha_device_factory, new_device())
    assert entry(hass, OLD_ID).name is None
    assert entry(hass, OLD_ID).icon is None


# --------------------------------------------------------------------------- ways to remove


async def test_e4_legacy_single_component_topics_are_removed_by_empty_payloads(
    recorder_mock, hass, freezer, ha_device_factory, caplog
):
    old = await old_phase(hass, freezer, ha_device_factory, LEGACY_TOPIC, LEGACY)
    assert entry(hass, OLD_ID).unique_id == OLD_UNIQUE_ID
    await at(hass, freezer, "12:15:10")
    await old.publish(LEGACY_TOPIC, "")
    assert entry(hass, OLD_ID) is None
    assert devices(hass) == set()

    new = await new_phase(hass, freezer, ha_device_factory, new_device())
    assert OLD_ID in new.entity_ids()
    await assert_continuous(hass, OLD_ID)
    assert problems(caplog) == []


async def test_e7_removing_the_device_in_ha_clears_the_retained_discovery(
    recorder_mock, hass, freezer, ha_device_factory, mqtt_client_mock
):
    old = await old_phase(hass, freezer, ha_device_factory)
    sent_before = len(mqtt_client_mock.publish.call_args_list)

    dr.async_get(hass).async_remove_device(old.device_entry().id)
    await hass.async_block_till_done()

    published = [call.args[:4] for call in mqtt_client_mock.publish.call_args_list[sent_before:]]
    assert published == [(OLD_TOPIC, None, 0, True)]          # empty payload, QoS 0, retained
    assert entry(hass, OLD_ID) is None

    new = await new_phase(hass, freezer, ha_device_factory, new_device())
    assert OLD_ID in new.entity_ids()
    await assert_continuous(hass, OLD_ID)


async def test_e7b_removing_a_legacy_device_in_ha_clears_each_component_topic(
    recorder_mock, hass, freezer, ha_device_factory, mqtt_client_mock
):
    old = await old_phase(hass, freezer, ha_device_factory, LEGACY_TOPIC, LEGACY)
    sent_before = len(mqtt_client_mock.publish.call_args_list)
    dr.async_get(hass).async_remove_device(old.device_entry().id)
    await hass.async_block_till_done()
    published = [call.args[:4] for call in mqtt_client_mock.publish.call_args_list[sent_before:]]
    assert published == [(LEGACY_TOPIC, None, 0, True)]
    assert entry(hass, OLD_ID) is None


# --------------------------------------------------------------------------- migrate_discovery


async def test_e5_migrate_discovery_with_unchanged_unique_ids_keeps_the_registry_entry(
    recorder_mock, hass, freezer, ha_device_factory, caplog
):
    """Legacy topics -> device topic with the SAME unique_id: nothing is lost, not even
    the customised id and name. Not our path (the ids change), but the reference."""
    old = await old_phase(hass, freezer, ha_device_factory, LEGACY_TOPIC, LEGACY, rename_to=CUSTOM_ID)
    before = entry(hass, CUSTOM_ID)

    await old.publish(LEGACY_TOPIC, MIGRATE)
    assert hass.states.get(CUSTOM_ID) is None               # unloaded, but still registered
    assert entry(hass, CUSTOM_ID).id == before.id
    await old.publish(OLD_TOPIC, dumps(old_device()))
    caplog.clear()
    await old.publish(LEGACY_TOPIC, "")
    # the documented last step is answered with a warning and changes nothing
    assert "conflicting MQTT discovery message" in "\n".join(problems(caplog))

    await at(hass, freezer, "12:15:30")
    await old.publish(OLD_STATE_TOPIC, "23")
    after = entry(hass, CUSTOM_ID)
    assert after.id == before.id and after.entity_id == CUSTOM_ID and after.name == "Kitchen"
    assert numbers(await history(hass, CUSTOM_ID)) == [20, 21, 22, 23]


async def test_e5b_migrate_discovery_from_one_device_topic_to_another_with_unchanged_unique_ids(
    recorder_mock, hass, freezer, ha_device_factory
):
    """A device that is already on device-based discovery can move to another device
    topic and another dev.ids and keep its registry entry, if the unique_id stays."""
    old = await old_phase(hass, freezer, ha_device_factory, rename_to=CUSTOM_ID)
    before = entry(hass, CUSTOM_ID)
    same_unique_id = with_cmp(BASE_M, "temperature", {"uniq_id": OLD_UNIQUE_ID})

    await old.publish(OLD_TOPIC, MIGRATE)
    new = await ha_device_factory(TOPIC, dumps(same_unique_id))
    await old.publish(OLD_TOPIC, "")
    await new.publish(AVAILABILITY_TOPIC, "online")
    await at(hass, freezer, "12:15:30")
    await new.publish(STATE_TOPIC, sample(temperature=23.0))

    after = entry(hass, CUSTOM_ID)
    assert after.id == before.id and after.name == "Kitchen"
    assert CUSTOM_ID in new.entity_ids()
    assert devices(hass) == {"Exp Device"}
    assert numbers(await history(hass, CUSTOM_ID))[-1] == 23


async def test_e5c_migrate_discovery_before_new_unique_ids_is_a_trap(
    recorder_mock, hass, freezer, ha_device_factory
):
    """With NEW unique_ids the flag does harm: the empty payload then only unloads the
    old entities, their registry entries keep the entity ids, the new ones get _2."""
    old = await old_phase(hass, freezer, ha_device_factory)
    await old.publish(OLD_TOPIC, MIGRATE)
    await old.publish(OLD_TOPIC, "")
    assert entry(hass, OLD_ID).unique_id == OLD_UNIQUE_ID          # still registered
    assert devices(hass) == {"Old Station"}

    new = await new_phase(hass, freezer, ha_device_factory, new_device())
    assert OLD_ID + "_2" in new.entity_ids()


async def test_e5d_same_unique_id_on_a_second_topic_without_the_flag_is_ignored(
    recorder_mock, hass, freezer, ha_device_factory, caplog
):
    await old_phase(hass, freezer, ha_device_factory)
    new = await ha_device_factory(TOPIC, dumps(with_cmp(BASE_M, "temperature", {"uniq_id": OLD_UNIQUE_ID})))
    assert TEMP not in new.entity_ids()
    assert entry(hass, OLD_ID).unique_id == OLD_UNIQUE_ID
    assert "is already used by sensor.old_station_temperature" in "\n".join(problems(caplog))


async def test_e5e_same_unique_id_after_removal_restores_the_entry_but_not_a_customised_id(
    recorder_mock, hass, freezer, ha_device_factory
):
    """Remove, then announce the same unique_id elsewhere: Home Assistant restores the
    deleted registry entry (name), but the entity_id comes from the new def_ent_id."""
    old = await old_phase(hass, freezer, ha_device_factory, rename_to=CUSTOM_ID)
    before = entry(hass, CUSTOM_ID)
    await old.remove()
    new = await ha_device_factory(TOPIC, dumps(with_cmp(BASE_M, "temperature", {"uniq_id": OLD_UNIQUE_ID})))
    assert CUSTOM_ID not in new.entity_ids()
    restored = entry(hass, TEMP)
    assert restored.id == before.id and restored.name == "Kitchen"


# --------------------------------------------------------------------------- changed meaning


async def test_e6_changed_unit_under_a_reused_id(recorder_mock, hass, freezer, ha_device_factory, caplog):
    """Uptime in seconds (duration, measurement) replaced by the boot-time sensor under the
    same entity id: no statistics issue is raised, the old rows simply end, and the
    history of the id mixes numbers with timestamps."""
    old_uptime = "sensor.old_station_uptime"
    await at(hass, freezer, "12:00:01")
    old = await ha_device_factory(OLD_TOPIC, dumps({
        "dev": {"ids": "old_station", "name": "Old Station"}, "o": {"name": "old"},
        "cmps": {"uptime": {"p": "sensor", "uniq_id": "old_uptime", "def_ent_id": old_uptime,
                            "stat_t": "old/station/uptime", "dev_cla": "duration",
                            "unit_of_meas": "s", "stat_cla": "measurement"}},
    }))
    for clock, value in (("12:00:10", "100"), ("12:05:10", "400"), ("12:10:10", "700")):
        await at(hass, freezer, clock)
        await old.publish("old/station/uptime", value)
    await at(hass, freezer, "12:15:01")
    await compile_statistics(hass, "12:00:00", "12:05:00", "12:10:00")
    await old.remove()

    new = await new_phase(hass, freezer, ha_device_factory, with_cmp(BASE_M, "uptime", {"def_ent_id": old_uptime}))

    assert old_uptime in new.entity_ids() and UPTIME not in new.entity_ids()
    recorded = await history(hass, old_uptime)
    assert numbers(recorded) == [100, 400, 700]
    assert recorded[-1] == "2026-12-23T12:20:30+00:00"
    assert len(await statistics(hass, old_uptime)) == 3                 # no new rows
    assert await statistics_issues(hass) == {}
    assert problems(caplog) == []


async def _value_device(factory, topic, ids, unique_id, **component):
    return await factory(topic, dumps({
        "dev": {"ids": ids, "name": "Old Station"}, "o": {"name": "old"},
        "cmps": {"value": {"p": "sensor", "uniq_id": unique_id, "def_ent_id": "sensor.old_station_value",
                           "stat_t": "old/station/value", "stat_cla": "measurement", **component}},
    }))


async def _unit_change(hass, freezer, factory, old_component, old_values, new_component, new_values):
    await at(hass, freezer, "12:00:01")
    old = await _value_device(factory, OLD_TOPIC, "old_station", "old_value", **old_component)
    for clock, value in zip(("12:00:10", "12:05:10", "12:10:10"), old_values, strict=True):
        await at(hass, freezer, clock)
        await old.publish("old/station/value", value)
    await at(hass, freezer, "12:15:01")
    await compile_statistics(hass, "12:00:00", "12:05:00", "12:10:00")
    await old.remove()
    new = await _value_device(factory, "homeassistant/device/new_station/config", "new_station",
                              "new_value", **new_component)
    for clock, value in zip(("12:15:30", "12:20:30"), new_values, strict=True):
        await at(hass, freezer, clock)
        await new.publish("old/station/value", value)
    await at(hass, freezer, "12:25:01")
    await compile_statistics(hass, "12:15:00", "12:20:00")


async def test_e6b_unit_that_cannot_be_converted_stops_the_statistics(
    recorder_mock, hass, freezer, ha_device_factory, caplog
):
    await _unit_change(hass, freezer, ha_device_factory,
                       {"unit_of_meas": "ppm"}, ("100", "110", "120"),
                       {"unit_of_meas": "µg/m³"}, ("5", "6"))
    assert await statistics_issues(hass) == {"sensor.old_station_value": ["units_changed"]}
    assert "cannot be converted to the unit of previously compiled statistics" in "\n".join(problems(caplog))
    assert 5.0 not in means(await statistics(hass, "sensor.old_station_value"))
    assert numbers(await history(hass, "sensor.old_station_value")) == [100, 110, 120, 5, 6]


async def test_e6c_unit_of_the_same_device_class_is_converted(
    recorder_mock, hass, freezer, ha_device_factory, caplog
):
    await _unit_change(hass, freezer, ha_device_factory,
                       {"dev_cla": "pressure", "unit_of_meas": "Pa"}, ("100000", "100100", "100200"),
                       {"dev_cla": "pressure", "unit_of_meas": "hPa"}, ("1003", "1004"))
    assert await statistics_issues(hass) == {}
    assert means(await statistics(hass, "sensor.old_station_value")) == [1000.0, 1000.967, 1001.967, 1002.9, 1003.9]
    assert problems(caplog) == []


async def test_e6d_dropped_state_class_stops_the_statistics_and_raises_an_issue(
    recorder_mock, hass, freezer, ha_device_factory
):
    old = await old_phase(hass, freezer, ha_device_factory)
    await old.remove()
    await new_phase(hass, freezer, ha_device_factory,
                    with_cmp(BASE_M, "temperature", {"def_ent_id": OLD_ID}, drop=("stat_cla",)))
    assert await statistics_issues(hass) == {OLD_ID: ["state_class_removed"]}
    assert means(await statistics(hass, OLD_ID)) == OLD_MEANS


# --------------------------------------------------------------------------- way back


async def test_e8_rollback_to_the_old_firmware_restores_the_old_entry_and_continues(
    recorder_mock, hass, freezer, ha_device_factory, caplog
):
    old = await old_phase(hass, freezer, ha_device_factory)
    old_entry_id = entry(hass, OLD_ID).id
    await at(hass, freezer, "12:15:10")
    await old.remove()
    new = await new_phase(hass, freezer, ha_device_factory, new_device())

    await new.remove()
    await old.discover()
    await at(hass, freezer, "12:25:30")
    await old.publish(OLD_STATE_TOPIC, "25")

    await at(hass, freezer, "12:30:01")
    await compile_statistics(hass, "12:25:00")

    assert entry(hass, OLD_ID).id == old_entry_id
    assert numbers(await history(hass, OLD_ID)) == [20, 21, 22, 23, 24, 25]
    rows = await statistics(hass, OLD_ID)
    assert means(rows)[:5] == OLD_MEANS + NEW_MEANS
    assert len(rows) == 6 and 24.0 < rows[5]["mean"] <= 25.0     # one series, also after the way back
    assert await statistics_issues(hass) == {}
    assert problems(caplog) == []


# --------------------------------------------------------------------------- after the migration


async def test_e9_dropping_the_override_in_a_later_release_does_not_rename(
    hass, ha_device_factory, mqtt_client_mock, caplog
):
    """While the registry entry exists, def_ent_id is not looked at again: a release without
    the HA_OID_ line keeps the id, also across a restart of MQTT. But see test_e9b: the
    override is applied again when a DELETED entry is restored, so it must stay for good."""
    from unittest.mock import Mock

    dev = await ha_device_factory(TOPIC, dumps(new_device()))
    assert OLD_ID in dev.entity_ids()

    await dev.discover(dumps(BASE_M))                      # def_ent_id back to the default
    assert OLD_ID in dev.entity_ids() and TEMP not in dev.entity_ids()

    # Reload the MQTT integration and replay the retained config, as after a restart.
    mqtt_client_mock.on_socket_close(mqtt_client_mock, None, Mock(fileno=Mock(return_value=-1)))
    await hass.config_entries.async_reload(hass.config_entries.async_entries("mqtt")[0].entry_id)
    await hass.async_block_till_done()
    await dev.discover(replay=True)
    assert OLD_ID in dev.entity_ids() and TEMP not in dev.entity_ids()
    assert problems(caplog) == []
