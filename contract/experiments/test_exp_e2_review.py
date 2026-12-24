"""Experiment (e), second part: the cases found by the review of the first part.

Each test states what was observed in Home Assistant core; see docs/EXPERIMENTS.md.
"""

from __future__ import annotations

from datetime import timedelta
from functools import partial

from homeassistant.components.recorder import get_instance
from homeassistant.helpers import area_registry as ar, device_registry as dr, entity_registry as er
from pytest_homeassistant.components.recorder.common import statistics_during_period

from exp_common import AVAILABILITY_TOPIC, BASE_M, STATE_TOPIC, TEMP, TOPIC, dumps, problems, sample, with_cmp
from exp_recorder import at, compile_statistics, history, moment, numbers, statistics, statistics_issues
from test_exp_e_migration import (
    OLD_ID, OLD_STATE_TOPIC, OLD_TOPIC, devices, entry, new_device, new_phase, old_device, old_phase,
)

ENERGY_ID = "sensor.old_station_energy"
ENERGY_TOPIC = "old/station/energy"
OLD_RSSI_ID = "sensor.old_station_rssi"


async def hourly(hass, statistic_id):
    result = await get_instance(hass).async_add_executor_job(
        partial(statistics_during_period, hass, moment("00:00:00"),
                moment("23:59:59") + timedelta(seconds=1), {statistic_id}, "hour")
    )
    return result.get(statistic_id, [])


# --------------------------------------------------------------------------- e9b


async def test_e9b_def_ent_id_is_applied_again_when_a_deleted_entry_is_restored(
    recorder_mock, hass, freezer, ha_device_factory, caplog
):
    """The override is NOT needed only once. Create with the override, republish without it
    (the id stays, e9), remove the device, announce again without the override: the restored
    entry takes the default id, and nothing is logged."""
    await at(hass, freezer, "12:00:01")
    dev = await ha_device_factory(TOPIC, dumps(new_device()))
    await dev.publish(AVAILABILITY_TOPIC, "online")
    await dev.publish(STATE_TOPIC, sample(temperature=20.0))
    assert OLD_ID in dev.entity_ids()

    await dev.discover(dumps(BASE_M))                      # a later release without HA_OID_
    assert OLD_ID in dev.entity_ids() and TEMP not in dev.entity_ids()

    await dev.remove()                                     # e.g. deleted in the UI, or an empty payload
    await dev.discover(dumps(BASE_M))
    await dev.publish(AVAILABILITY_TOPIC, "online")
    await at(hass, freezer, "12:05:01")
    await dev.publish(STATE_TOPIC, sample(temperature=21.0))

    assert TEMP in dev.entity_ids() and OLD_ID not in dev.entity_ids()
    # The restored entry is renamed, and the recorder moves what was recorded to the new id:
    # the history is not lost, but every automation, dashboard and script that used the old id is broken.
    assert await history(hass, OLD_ID) == []
    assert numbers(await history(hass, TEMP)) == [20, 21]
    assert problems(caplog) == []


async def test_e9c_with_the_override_kept_a_restored_entry_keeps_the_old_id(
    recorder_mock, hass, freezer, ha_device_factory, caplog
):
    await at(hass, freezer, "12:00:01")
    dev = await ha_device_factory(TOPIC, dumps(new_device()))
    await dev.publish(AVAILABILITY_TOPIC, "online")
    await dev.publish(STATE_TOPIC, sample(temperature=20.0))
    await dev.remove()
    await dev.discover(dumps(new_device()))
    await dev.publish(AVAILABILITY_TOPIC, "online")
    await at(hass, freezer, "12:05:01")
    await dev.publish(STATE_TOPIC, sample(temperature=21.0))
    assert OLD_ID in dev.entity_ids() and TEMP not in dev.entity_ids()
    assert numbers(await history(hass, OLD_ID)) == [20, 20, 21]  # 20 twice: the restored last state
    assert await history(hass, TEMP) == []
    assert problems(caplog) == []


# --------------------------------------------------------------------------- statistics


async def test_e1c_hourly_statistics_continue_under_the_old_id(
    recorder_mock, hass, freezer, ha_device_factory, caplog
):
    """The long-term table (hourly rows, kept forever) and not only the 5-minute one.
    An hourly row is written when the period that ends the hour (minute 55) is compiled."""
    await at(hass, freezer, "12:00:01")
    old = await ha_device_factory(OLD_TOPIC, dumps(old_device()))
    value = 20
    for minute in range(0, 60, 5):
        await at(hass, freezer, f"12:{minute:02d}:10")
        await old.publish(OLD_STATE_TOPIC, str(value))
        value += 1
    await at(hass, freezer, "13:00:01")
    await compile_statistics(hass, *[f"12:{minute:02d}:00" for minute in range(0, 60, 5)])
    before = await hourly(hass, OLD_ID)
    assert len(before) == 1

    await old.remove()
    assert len(await hourly(hass, OLD_ID)) == 1            # removal deletes no statistics
    new = await ha_device_factory(TOPIC, dumps(new_device()))
    await new.publish(AVAILABILITY_TOPIC, "online")
    for minute in range(0, 60, 5):
        await at(hass, freezer, f"13:{minute:02d}:10")
        await new.publish(STATE_TOPIC, sample(temperature=float(value)))
        value += 1
    await at(hass, freezer, "14:00:01")
    await compile_statistics(hass, *[f"13:{minute:02d}:00" for minute in range(0, 60, 5)])

    rows = await hourly(hass, OLD_ID)
    assert len(rows) == 2
    assert rows[0] == before[0]                            # the old hour is untouched
    assert 20 < rows[0]["mean"] < 31 < rows[1]["mean"] < 44
    assert rows[1]["min"] == 31.0 and rows[1]["max"] == 43.0   # 31 carried over from the old entity
    assert await statistics_issues(hass) == {}
    assert problems(caplog) == []


def _energy(ids: str, unique_id: str) -> dict:
    return {"dev": {"ids": ids, "name": "Old Station"}, "o": {"name": "old"},
            "cmps": {"e": {"p": "sensor", "uniq_id": unique_id, "def_ent_id": ENERGY_ID, "stat_t": ENERGY_TOPIC,
                           "dev_cla": "energy", "unit_of_meas": "Wh", "stat_cla": "total_increasing"}}}


async def test_e1d_a_sum_statistic_continues_without_a_jump(
    recorder_mock, hass, freezer, ha_device_factory, caplog
):
    """total_increasing: the running sum goes on from the old entity's last value."""
    await at(hass, freezer, "12:00:01")
    old = await ha_device_factory(OLD_TOPIC, dumps(_energy("old_station", "old_e")))
    for clock, value in (("12:00:10", "100"), ("12:05:10", "110"), ("12:10:10", "120")):
        await at(hass, freezer, clock)
        await old.publish(ENERGY_TOPIC, value)
    await at(hass, freezer, "12:15:01")
    await compile_statistics(hass, "12:00:00", "12:05:00", "12:10:00")
    await old.remove()

    new = await ha_device_factory("homeassistant/device/n/config", dumps(_energy("new_station", "new_e")))
    for clock, value in (("12:15:30", "130"), ("12:20:30", "140")):
        await at(hass, freezer, clock)
        await new.publish(ENERGY_TOPIC, value)
    await at(hass, freezer, "12:25:01")
    await compile_statistics(hass, "12:15:00", "12:20:00")

    rows = await statistics(hass, ENERGY_ID)
    assert [(row["state"], row["sum"]) for row in rows] == [
        (100.0, 0.0), (110.0, 10.0), (120.0, 20.0), (130.0, 30.0), (140.0, 40.0)]
    assert await statistics_issues(hass) == {}
    assert problems(caplog) == []


# --------------------------------------------------------------------------- what the owner must redo


async def test_e3d_a_user_enabled_diagnostic_comes_back_disabled(recorder_mock, hass, freezer, ha_device_factory):
    """The old RSSI entity was enabled and recording. The new one is announced with en:false,
    takes the old id, and is disabled by the integration: nothing is recorded until the owner
    enables it again."""
    await at(hass, freezer, "12:00:01")
    config = old_device()
    config["cmps"]["rssi"] = {"p": "sensor", "uniq_id": "old_rssi", "def_ent_id": OLD_RSSI_ID,
                              "stat_t": "old/station/rssi", "dev_cla": "signal_strength",
                              "unit_of_meas": "dBm", "stat_cla": "measurement"}
    old = await ha_device_factory(OLD_TOPIC, dumps(config))
    await old.publish("old/station/rssi", "-60")
    assert entry(hass, OLD_RSSI_ID).disabled_by is None
    await old.remove()

    new = await ha_device_factory(TOPIC, dumps(with_cmp(new_device(), "rssi", {"def_ent_id": OLD_RSSI_ID})))
    await new.publish(AVAILABILITY_TOPIC, "online")
    await at(hass, freezer, "12:05:01")
    await new.publish(STATE_TOPIC, sample())
    assert entry(hass, OLD_RSSI_ID).unique_id == "exp_device_rssi"
    assert entry(hass, OLD_RSSI_ID).disabled_by is er.RegistryEntryDisabler.INTEGRATION
    assert hass.states.get(OLD_RSSI_ID) is None
    assert numbers(await history(hass, OLD_RSSI_ID)) == [-60]


async def test_e3e_device_area_and_name_follow_the_device_identifier(recorder_mock, hass, freezer, ha_device_factory):
    """Area and the user's device name are kept with the deleted device entry and restored
    when a device with the SAME identifier (dev.ids) is announced; a new identifier starts empty."""
    old = await old_phase(hass, freezer, ha_device_factory)
    area = ar.async_get(hass).async_create("Kitchen")
    dr.async_get(hass).async_update_device(old.device_entry().id, area_id=area.id, name_by_user="My station")
    await hass.async_block_till_done()
    await old.remove()

    new = await ha_device_factory(TOPIC, dumps(new_device()))            # dev.ids = exp_device
    assert new.device_entry().area_id is None
    assert new.device_entry().name_by_user is None
    await new.remove()

    config = new_device()
    config["dev"]["ids"] = "old_station"                                 # the old identifier
    same = await ha_device_factory("homeassistant/device/x/config", dumps(config))
    assert same.device_entry().area_id == area.id
    assert same.device_entry().name_by_user == "My station"
    # The entities are new (new unique ids): their own settings start empty, the area comes from the device.
    assert entry(hass, OLD_ID).unique_id == "exp_device_temperature"
    assert entry(hass, OLD_ID).name is None
    assert devices(hass) == {"Exp Device"}
