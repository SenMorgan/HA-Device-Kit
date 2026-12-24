"""Experiment (b): what a changed discovery payload does to the state of existing entities.

Claim (rule 6.10): changing any discovery field, even the version, marks every sensor
with exp_aft unavailable until the next state message.

Verdict: TRUE. Precisely: an entity with exp_aft whose merged config changed (the dev and
o blocks are part of every component's config) is reset to unavailable; entities without
exp_aft keep their state; an identical payload is ignored. See docs/EXPERIMENTS.md.
"""

from __future__ import annotations

from exp_common import (
    BASE_B, BASE_M, REASON, RELAY, RELAY_STATE_TOPIC, RSSI, SAMPLE, STATE_TOPIC, TEMP, TOPIC,
    UPTIME, dumps, problems, rssi_enabled, sample, with_cmp, with_sw,
)

M = rssi_enabled(BASE_M)
SENSORS = (TEMP, RSSI, REASON, UPTIME)


def states(dev):
    return {entity: dev.state(entity) for entity in (*SENSORS, RELAY)}


async def test_b0_expiring_sensors_start_unavailable_until_the_first_state(dev):
    """After the first discovery nothing with exp_aft has a value."""
    assert {dev.state(entity) for entity in SENSORS} == {"unavailable"}
    assert dev.state(RELAY) == "unknown"
    await dev.publish(STATE_TOPIC, SAMPLE)
    assert dev.state(TEMP) == "22.4"


async def test_b1_sw_bump_marks_expiring_sensors_unavailable(dev, caplog):
    await dev.publish(STATE_TOPIC, SAMPLE)
    assert dev.state(TEMP) == "22.4"

    await dev.discover(dumps(with_sw(M, "2.0.1")))

    assert dev.device_entry().sw_version == "2.0.1"
    assert {dev.state(entity) for entity in SENSORS} == {"unavailable"}
    await dev.advance(5)                                  # it does not heal by itself
    assert dev.state(TEMP) == "unavailable"
    await dev.publish(STATE_TOPIC, SAMPLE)
    assert dev.state(TEMP) == "22.4"
    assert problems(caplog) == []


async def test_b1b_only_the_changed_expiring_component_is_reset(dev):
    """With dev and o untouched, a change inside one component resets only that one."""
    await dev.publish(STATE_TOPIC, SAMPLE)
    await dev.discover(dumps(with_cmp(M, "temperature", {"name": "Air temperature"})))
    assert dev.state(TEMP) == "unavailable"
    assert dev.state(RSSI) == "-61"
    assert dev.state(REASON) == "power_on"
    await dev.publish(STATE_TOPIC, SAMPLE)
    assert dev.attributes(TEMP)["friendly_name"] == "Exp Device Air temperature"


async def test_b1c_a_change_in_a_component_without_expiry_resets_nothing(dev):
    await dev.publish(STATE_TOPIC, SAMPLE)
    await dev.publish(RELAY_STATE_TOPIC, "ON")
    await dev.discover(dumps(with_cmp(M, "relay", {"name": "Relay 2"})))
    assert dev.state(TEMP) == "22.4"
    assert dev.state(RELAY) == "on"
    assert dev.attributes(RELAY)["friendly_name"] == "Exp Device Relay 2"


async def test_b2_identical_payload_changes_nothing(dev, caplog):
    await dev.publish(STATE_TOPIC, SAMPLE)
    await dev.publish(RELAY_STATE_TOPIC, "ON")
    before = states(dev)
    await dev.discover(dumps(M))
    assert states(dev) == before
    assert problems(caplog) == []


async def test_b2b_identical_payload_does_not_restart_the_expiry_timer(dev):
    await dev.publish(STATE_TOPIC, SAMPLE)
    await dev.advance(600)
    await dev.discover(dumps(M))
    await dev.advance(299)
    assert dev.state(TEMP) == "22.4"
    await dev.advance(2)
    assert dev.state(TEMP) == "unavailable"


async def test_b3_switch_is_not_affected(dev):
    await dev.publish(RELAY_STATE_TOPIC, "ON")
    await dev.discover(dumps(with_sw(M, "2.0.1")))
    assert dev.state(RELAY) == "on"


async def test_b4_discovery_then_state_without_waiting(dev):
    """Changed discovery and the state document back to back: the value is taken."""
    await dev.publish(STATE_TOPIC, SAMPLE)
    dev.publish_nowait(TOPIC, dumps(with_sw(M, "2.0.1")))
    dev.publish_nowait(STATE_TOPIC, sample(temperature=23.5))
    await dev.hass.async_block_till_done()
    assert dev.device_entry().sw_version == "2.0.1"
    assert dev.state(TEMP) == "23.5"


async def test_b4b_first_discovery_then_state_without_waiting(ha_device_factory):
    """The very first discovery and a state document in one burst.

    In this harness the value is taken, because messages are injected behind the broker.
    What a real broker does is NOT settled here: Home Assistant asks the broker for the state
    topic only after it has processed the discovery (and it debounces SUBSCRIBE), so a QoS 0,
    non-retained state sent right after the FIRST discovery may never be delivered. That is a
    risk read from the code, not an observation: the mocked client never acknowledges a
    SUBSCRIBE, so nothing about subscriptions can be asserted here. It is to be settled against
    a real Mosquitto in the Docker testbed.
    """
    dev = await ha_device_factory(TOPIC, dumps(BASE_B), discover=False)
    dev.publish_nowait(TOPIC, dumps(BASE_B))
    dev.publish_nowait(STATE_TOPIC, sample(awake_ms=900))
    await dev.hass.async_block_till_done()
    assert dev.state(TEMP) == "22.4"


async def test_b5_class_b_sw_bump_then_state_in_one_wake_up(ha_device_factory):
    dev = await ha_device_factory(TOPIC, dumps(BASE_B))
    await dev.publish(STATE_TOPIC, sample(awake_ms=900))
    await dev.publish(RELAY_STATE_TOPIC, "ON")
    await dev.discover(dumps(with_sw(BASE_B, "2.0.1")))
    assert dev.state(TEMP) == "unavailable"
    assert dev.state(RELAY) == "on"
    dev.publish_nowait(TOPIC, dumps(with_sw(BASE_B, "2.0.2")))
    dev.publish_nowait(STATE_TOPIC, sample(awake_ms=900, temperature=23.5))
    await dev.hass.async_block_till_done()
    assert dev.state(TEMP) == "23.5"
    assert dev.state("sensor.exp_device_awake_ms") == "900"


async def test_b6_retained_replay_of_a_known_topic_is_ignored(dev):
    """Test-method note: Home Assistant drops a second retain-flagged message on a topic,
    so updates must be delivered as live publishes (retain flag clear), as a broker does."""
    await dev.discover(dumps(with_sw(M, "2.0.1")), replay=True)
    assert dev.device_entry().sw_version == "2.0.1"
    await dev.discover(dumps(with_sw(M, "2.0.2")), replay=True)
    assert dev.device_entry().sw_version == "2.0.1"
