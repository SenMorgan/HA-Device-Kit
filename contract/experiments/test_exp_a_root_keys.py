"""Experiment (a): which keys Home Assistant accepts in the root of a device discovery payload.

Claim (rule 6.2): only dev, o, cmps, avty_t and stat_t may appear in the root; any other
root key, "~" included, invalidates the whole message.

Verdict: PARTLY. "~" and every entity-level key do invalidate the whole device (a1), but
Home Assistant also accepts its shared options in the root (a1b). See docs/EXPERIMENTS.md.
"""

from __future__ import annotations

import pytest

from exp_common import (
    published,
    AVAILABILITY_TOPIC, BASE_B, BASE_M, INVALID_DEVICE_LOG, RELAY, SAMPLE, STATE_TOPIC, TEMP,
    TOPIC, dumps, problems, with_cmp, with_root,
)


@pytest.mark.parametrize(
    "extra",
    [
        {"~": "exp-device"},
        {"ret": True},
        {"exp_aft": 900},
        {"val_tpl": "{{ value }}"},
        {"frobnicate": 1},
        {"name": "x"},
        {"uniq_id": "x"},
        {"json_attr_t": "exp-device/attr"},
        {"en": False},
        {"enc": "utf-8"},          # not an abbreviation the device schema knows; "encoding" is valid
    ],
    ids=lambda extra: next(iter(extra)),
)
async def test_a1_extra_root_key_rejects_whole_device(ha_device_factory, caplog, extra):
    dev = await ha_device_factory(TOPIC, dumps(with_root(BASE_M, extra)))
    assert dev.entity_ids() == set()
    assert dev.device_entry() is None
    assert INVALID_DEVICE_LOG in caplog.text


@pytest.mark.parametrize(
    "extra",
    [
        {"qos": 0},
        {"encoding": "utf-8"},
        {"cmd_t": "exp-device/set"},
        {"avty_mode": "all"},
        {"pl_avail": "online", "pl_not_avail": "offline"},
        {"message_expiry_interval": 60},
    ],
    ids=lambda extra: next(iter(extra)),
)
async def test_a1b_shared_option_root_keys_are_accepted(ha_device_factory, caplog, extra):
    """OBSERVED: the claim is too broad. Home Assistant accepts its "shared options" in the root.

    The kit emits none of them and lint rejects them, so the rule stays stricter than HA.
    """
    dev = await ha_device_factory(TOPIC, dumps(with_root(BASE_M, extra)))
    assert TEMP in dev.entity_ids()
    assert problems(caplog) == []


@pytest.mark.parametrize("base", [BASE_M, BASE_B], ids=["class_m", "class_b"])
async def test_a2_allowed_root_keys_accepted(ha_device_factory, caplog, base):
    dev = await ha_device_factory(TOPIC, dumps(base))
    expected = {f"sensor.exp_device_{key}" for key in base["cmps"] if key != "relay"} | {RELAY}
    assert dev.entity_ids() == expected
    assert problems(caplog) == []


async def test_a3_unknown_key_inside_component_is_tolerated(ha_device_factory, caplog):
    """An unknown key in a component is dropped silently; the entity is created."""
    dev = await ha_device_factory(TOPIC, dumps(with_cmp(BASE_M, "temperature", {"frobnicate": 1})))
    await dev.publish(AVAILABILITY_TOPIC, "online")
    await dev.publish(STATE_TOPIC, SAMPLE)
    assert dev.state(TEMP) == "22.4"
    assert problems(caplog) == []


async def test_a3b_invalid_value_inside_component_drops_only_that_component(ha_device_factory, caplog):
    """A component that fails its platform schema is skipped with an error; siblings are created."""
    dev = await ha_device_factory(TOPIC, dumps(with_cmp(BASE_M, "temperature", {"ent_cat": "config"})))
    ids = dev.entity_ids()
    assert TEMP not in ids
    assert RELAY in ids and "sensor.exp_device_uptime" in ids
    assert any("temperature" in line for line in problems(caplog))


async def test_a3c_placeholder_component_of_rule_6_9_is_accepted(ha_device_factory, caplog):
    """{"p":"sensor"} alone (the removal marker of rule 6.9) is valid and creates nothing."""
    dev = await ha_device_factory(TOPIC, dumps(with_cmp(BASE_M, "old_value", {"p": "sensor"})))
    assert "sensor.exp_device_old_value" not in dev.entity_ids()
    assert TEMP in dev.entity_ids()
    assert problems(caplog) == []


async def test_a4_button_ignores_inherited_root_stat_t(ha_device_factory, mqtt_client_mock, caplog):
    config = with_cmp(BASE_M, "restart", {
        "p": "button", "uniq_id": "exp_device_restart", "def_ent_id": "button.exp_device_restart",
        "cmd_t": "exp-device/restart/set", "dev_cla": "restart", "ent_cat": "config",
    })
    dev = await ha_device_factory(TOPIC, dumps(config))
    await dev.publish(AVAILABILITY_TOPIC, "online")
    assert "button.exp_device_restart" in dev.entity_ids()
    assert dev.state("button.exp_device_restart") == "unknown"
    # A JSON state document must not disturb the button.
    await dev.publish(STATE_TOPIC, SAMPLE)
    assert dev.state("button.exp_device_restart") == "unknown"
    # And it works: a press is published to its command topic, not retained.
    await dev.hass.services.async_call("button", "press", {"entity_id": "button.exp_device_restart"}, blocking=True)
    assert ("exp-device/restart/set", "PRESS", 0, False) in published(mqtt_client_mock)
    assert problems(caplog) == []


async def test_a4b_event_and_cover_with_own_topics_coexist_with_root_stat_t(ha_device_factory, mqtt_client_mock, caplog):
    config = with_cmp(BASE_M, "button_up", {
        "p": "event", "uniq_id": "exp_device_button_up", "def_ent_id": "event.exp_device_button_up",
        "stat_t": "exp-device/button_up/event", "evt_typ": ["press", "long_press"],
        "name": "Up button", "dev_cla": "button",
    })
    config = with_cmp(config, "cover", {
        "p": "cover", "uniq_id": "exp_device_cover", "def_ent_id": "cover.exp_device_cover",
        "cmd_t": "exp-device/cover/set", "set_pos_t": "exp-device/cover/position/set",
        "pos_t": "exp-device/cover/position", "stat_t": "exp-device/cover/state",
        "name": None, "dev_cla": "blind",
    })
    dev = await ha_device_factory(TOPIC, dumps(config))
    await dev.publish(AVAILABILITY_TOPIC, "online")
    await dev.publish(STATE_TOPIC, SAMPLE)
    await dev.publish("exp-device/cover/position", "40")
    await dev.publish("exp-device/cover/state", "stopped")
    await dev.publish("exp-device/button_up/event", '{"event_type":"press"}')
    assert dev.state("cover.exp_device_cover") == "open"
    assert dev.attributes("cover.exp_device_cover")["current_position"] == 40
    assert dev.attributes("event.exp_device_button_up")["event_type"] == "press"
    # Commands go to the cover's own topics.
    call = dev.hass.services.async_call
    await call("cover", "close_cover", {"entity_id": "cover.exp_device_cover"}, blocking=True)
    await call("cover", "set_cover_position", {"entity_id": "cover.exp_device_cover", "position": 30}, blocking=True)
    assert ("exp-device/cover/set", "CLOSE", 0, False) in published(mqtt_client_mock)
    assert ("exp-device/cover/position/set", "30", 0, False) in published(mqtt_client_mock)
    assert problems(caplog) == []


async def test_a5_switch_without_own_stat_t_inherits_root_topic(ha_device_factory, caplog):
    """Why rule 6.4 exists: without its own stat_t the switch reads the JSON state topic."""
    dev = await ha_device_factory(TOPIC, dumps(with_cmp(BASE_M, "relay", drop=("stat_t",))))
    await dev.publish(AVAILABILITY_TOPIC, "online")
    assert dev.state(RELAY) == "unknown"            # not optimistic: it has a state topic
    await dev.publish(STATE_TOPIC, "ON")              # the shared topic drives the switch
    assert dev.state(RELAY) == "on"
    await dev.publish(STATE_TOPIC, SAMPLE)            # a JSON document is not ON/OFF: ignored
    assert dev.state(RELAY) == "on"
    # and in the other direction the bare "ON" made every JSON sensor log a template error
    assert any("value_json" in line for line in problems(caplog))
