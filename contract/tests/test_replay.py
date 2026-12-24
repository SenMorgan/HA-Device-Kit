"""replay: what it would publish, and that it cannot be pointed at a production broker."""

from __future__ import annotations

from pathlib import Path

import pytest

from hakit_contract.contract import DeviceContract
from hakit_contract.replay import Step, announce_steps, check_host, main, message_steps, remove_steps

FIXTURES = Path(__file__).parent / "fixtures"


def test_announce_order_for_class_m():
    contract = DeviceContract.load(FIXTURES / "good_m")
    steps = announce_steps(contract, settle=3)
    assert steps[0] == Step("homeassistant/device/smart_blinds/config", contract.payload, True, 3)
    assert steps[1] == Step("smart-blinds/availability", "online", True)
    topics = [step.topic for step in steps]
    assert topics.index("smart-blinds/child_lock/state") < topics.index("smart-blinds/state")
    # The last state of each control topic, retained; the cover ends closed and stopped.
    assert Step("smart-blinds/child_lock/state", "OFF", True) in steps
    assert Step("smart-blinds/cover/state", "stopped", True) in steps
    assert Step("smart-blinds/cover/position", "0", True) in steps
    # One JSON state document, not retained, the first sample.
    states = [step for step in steps if step.topic == "smart-blinds/state"]
    assert len(states) == 1 and not states[0].retain and '"temperature":22.4' in states[0].payload


def test_announce_for_class_b_has_no_availability():
    steps = announce_steps(DeviceContract.load(FIXTURES / "good_b"))
    assert not [step for step in steps if step.topic.endswith("/availability")]
    assert "0123456789ab" in steps[0].payload


def test_announce_sends_one_sample_per_topic():
    steps = announce_steps(DeviceContract.load(FIXTURES / "good_e"))
    assert [s.topic for s in steps if not s.retain] == [
        "front-doorbell/line/state", "front-doorbell/firmware/state", "front-doorbell/last_caller/state"]


def test_remove_clears_everything_retained():
    steps = remove_steps(DeviceContract.load(FIXTURES / "good_m"))
    assert steps[0] == Step("homeassistant/device/smart_blinds/config", "", True)
    assert all(step.payload == "" and step.retain for step in steps)
    assert {"smart-blinds/availability", "smart-blinds/cover/position", "smart-blinds/speed/state"} <= {
        step.topic for step in steps}


def test_message_file(tmp_path):
    path = tmp_path / "old.yaml"
    path.write_text(
        "messages:\n"
        "  - {topic: homeassistant/sensor/old/config, payload: '{\"name\":\"Old\"}', retain: true, pause_after: 1}\n"
        "  - {topic: old/temperature, payload: 21.5}\n"
        "  - {topic: old/gone, payload: null, retain: true}\n", encoding="utf-8")
    assert message_steps(path) == [
        Step("homeassistant/sensor/old/config", '{"name":"Old"}', True, 1.0),
        Step("old/temperature", "21.5", False),
        Step("old/gone", "", True),
    ]


@pytest.mark.parametrize("host", ["192.0.2.10", "homeassistant.local", "core-mosquitto", "mosquitto.example.org", ""])
def test_any_other_host_is_refused(host):
    with pytest.raises(SystemExit, match="refusing"):
        check_host(host)
    with pytest.raises(SystemExit, match="refusing"):
        main([str(FIXTURES / "good_m"), "--host", host])


def test_testbed_hosts_are_accepted():
    for host in ("mosquitto", "localhost", "127.0.0.1"):
        check_host(host)
