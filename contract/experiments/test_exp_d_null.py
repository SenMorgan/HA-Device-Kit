"""Experiment (d): JSON null in the state document (rule 4.2).

Claim: null for a key makes that entity "unknown" and nothing else.

Verdict: TRUE for sensors read with "{{ value_json.<key> }}". See docs/EXPERIMENTS.md.
"""

from __future__ import annotations

import pytest

from exp_common import (
    AVAILABILITY_TOPIC, REASON, RSSI, SAMPLE, STATE_TOPIC, TEMP, UPTIME, problems, sample,
    sample_without,
)


@pytest.mark.parametrize(
    ("key", "entity"), [("temperature", TEMP), ("restart_reason", REASON), ("rssi", RSSI)]
)
async def test_d1_null_renders_unknown(dev, caplog, key, entity):
    await dev.publish(STATE_TOPIC, SAMPLE)
    assert dev.state(entity) not in ("unknown", "unavailable")
    await dev.publish(STATE_TOPIC, sample(**{key: None}))
    assert dev.state(entity) == "unknown"
    assert problems(caplog) == []


async def test_d1b_null_as_the_very_first_value_is_unknown(dev):
    await dev.publish(STATE_TOPIC, sample(temperature=None))
    assert dev.state(TEMP) == "unknown"


async def test_d2_null_does_not_touch_other_entities(dev):
    await dev.publish(STATE_TOPIC, SAMPLE)
    uptime = dev.state(UPTIME)
    await dev.publish(STATE_TOPIC, sample(temperature=None))
    assert dev.state(RSSI) == "-61"
    assert dev.state(REASON) == "power_on"
    assert dev.state(UPTIME) == uptime


async def test_d3_null_restarts_the_expiry_timer(dev):
    """A null is a message: the entity is unknown, not unavailable, until exp_aft after it."""
    await dev.publish(STATE_TOPIC, SAMPLE)
    await dev.advance(600)
    await dev.publish(STATE_TOPIC, sample(temperature=None))
    await dev.advance(899)                       # 1499 s after the last number
    assert dev.state(TEMP) == "unknown"
    await dev.advance(2)
    assert dev.state(TEMP) == "unavailable"
    await dev.publish(STATE_TOPIC, SAMPLE)
    assert dev.state(TEMP) == "22.4"


async def test_d4_missing_key_keeps_previous_value(dev, caplog):
    """Why every key is in every message: a missing key leaves the stale value and warns."""
    await dev.publish(STATE_TOPIC, SAMPLE)
    await dev.publish(STATE_TOPIC, sample_without("temperature"))
    assert dev.state(TEMP) == "22.4"
    assert any("has no attribute 'temperature'" in line for line in problems(caplog))


async def test_d4b_missing_key_keeps_the_stale_value_alive(dev):
    """OBSERVED: a message without the key also restarts that entity's expiry timer, so
    a stale number never expires while the device keeps publishing."""
    await dev.publish(STATE_TOPIC, SAMPLE)
    await dev.advance(600)
    await dev.publish(STATE_TOPIC, sample_without("temperature"))
    await dev.advance(899)                       # 1499 s after the last real value
    assert dev.state(TEMP) == "22.4"
    await dev.advance(2)
    assert dev.state(TEMP) == "unavailable"


async def test_d5_value_outside_the_enum_is_ignored_with_a_warning(dev, caplog):
    await dev.publish(STATE_TOPIC, SAMPLE)
    await dev.publish(STATE_TOPIC, sample(restart_reason="bogus"))
    assert dev.state(REASON) == "power_on"
    assert any("Ignoring invalid option" in line for line in problems(caplog))


async def test_d6_text_for_a_numeric_sensor_is_rejected_and_poisons_it(dev, caplog):
    """A string where a number belongs keeps the old state, logs an error, and the
    sensor turns unavailable at its next state write (here: availability) until a
    valid number or null arrives. Numbers are numbers or null, never text."""
    await dev.publish(STATE_TOPIC, SAMPLE)
    await dev.publish(STATE_TOPIC, sample(temperature="abc"))
    assert dev.state(TEMP) == "22.4"
    assert any("Value error while updating state" in line for line in problems(caplog))
    await dev.publish(AVAILABILITY_TOPIC, "offline")
    await dev.publish(AVAILABILITY_TOPIC, "online")
    assert dev.state(TEMP) == "unavailable"
    assert dev.state(RSSI) == "-61"
    await dev.publish(STATE_TOPIC, SAMPLE)
    assert dev.state(TEMP) == "22.4"


@pytest.mark.parametrize("payload", ["not json", ""], ids=["text", "empty"])
async def test_d7_non_json_state_payload_changes_nothing_but_logs_errors(dev, caplog, payload):
    await dev.publish(STATE_TOPIC, SAMPLE)
    await dev.publish(STATE_TOPIC, payload)
    assert dev.state(TEMP) == "22.4"
    assert any("value_json" in line for line in problems(caplog))
