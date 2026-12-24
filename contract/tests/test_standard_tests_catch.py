"""The standard tests must fail on a broken contract: each case damages one thing in a copy of a
fixture contract, runs one standard test on it in a fresh pytest process and expects a failure.

Without this file a standard test that asserts nothing would look exactly like one that works.
Three standard tests have no case here because no contract can break them; they guard Home
Assistant's own behaviour: test_discovery_change_then_state, test_same_payload_is_ignored and
test_remove_device (see docs/EXPERIMENTS.md b, b2 and e4 for the runs that would notice).
"""

from __future__ import annotations

import subprocess
import sys

import pytest

TEST_FILE = "from hakit_contract.standard_tests import *  # noqa: F403\n"


def rename_key(config):
    component = config["cmps"].pop("temperature")
    text = {k: v.replace("temperature", "temp") if k in ("uniq_id", "def_ent_id", "val_tpl") else v
            for k, v in component.items()}
    config["cmps"]["temp"] = text


def revive_tombstone(config):
    config["cmps"]["old_value"] = {
        "p": "sensor", "uniq_id": "smart_blinds_old_value", "def_ent_id": "sensor.smart_blinds_old_value",
        "val_tpl": "{{ value_json.old_value }}", "exp_aft": 900,
    }


def second_reader_of_temperature(config):
    config["cmps"]["driver_status"] = {
        "p": "sensor", "uniq_id": "smart_blinds_driver_status", "def_ent_id": "sensor.smart_blinds_driver_status",
        "val_tpl": "{{ value_json.temperature }}", "exp_aft": 900,
    }


def cmp(name, key, value, section="cmps"):
    return lambda config: config[section][name].update({key: value})


def expected_entity(entity_id, key, value):
    return lambda expected: expected["entities"][entity_id].update({key: value})


def wrong_sample(expected):
    expected["state_samples"][0]["expect"]["sensor.smart_blinds_temperature"] = "22.5"


def wrong_command(expected):
    expected["controls"]["switch.smart_blinds_child_lock"]["commands"][0]["expect_payload"] = "on"


def wrong_control_state(expected):
    expected["controls"]["number.smart_blinds_speed"]["states"][0]["expect"] = "8"


def wrong_event(expected):
    expected["events"]["event.smart_blinds_button_up"]["samples"][0]["expect_event_type"] = "long_press"


def wrong_device(expected):
    expected["device"]["model"] = "D1 mini"


CASES = [
    # (fixture, change to discovery.json, change to expected.yaml, the standard test that must fail, text in the output)
    ("good_m", rename_key, None, "test_entities_created_exactly", "sensor.smart_blinds_temp"),
    ("good_m", revive_tombstone, None, "test_entities_created_exactly", "sensor.smart_blinds_old_value"),
    ("good_m", rename_key, None, "test_lint_clean", "contract: "),
    # (A unit changed in the payload to °F would pass: Home Assistant converts temperatures to the system unit.)
    ("good_m", cmp("rssi", "unit_of_meas", "dB"), None, "test_entity_metadata", "unit"),
    ("good_m", None, expected_entity("sensor.smart_blinds_temperature", "unit", "°F"), "test_entity_metadata", "unit"),
    ("good_m", cmp("temperature", "ent_cat", "diagnostic"), None, "test_entity_metadata", "category"),
    ("good_m", cmp("restart_reason", "en", False), None, "test_entity_metadata", "enabled by default"),
    ("good_m", cmp("restart_reason", "name", "Reset reason"), None, "test_entity_metadata", "Restart reason"),
    ("good_m", None, expected_entity("sensor.smart_blinds_temperature", "state_class", None), "test_entity_metadata",
     "state_class"),
    ("good_m", None, expected_entity("sensor.smart_blinds_temperature", "device_class", "humidity"),
     "test_entity_metadata", "device_class"),
    ("good_m", None, wrong_device, "test_entity_metadata", "device model"),
    ("good_m", None, wrong_sample, "test_state_samples", "sample 1"),
    ("good_m", cmp("temperature", "val_tpl", "{{ value_json.temp }}"), None, "test_state_samples", "sample 1"),
    ("good_m", second_reader_of_temperature, None, "test_null_gives_unknown", "also changed"),
    ("good_m", lambda c: c.pop("avty_t"), None, "test_availability", "before online"),
    ("good_b", lambda c: c.update(avty_t="pool-thermometer/availability"), None, "test_availability", "unavailable"),
    ("good_m", cmp("temperature", "exp_aft", 600), None, "test_expiry", "at 899 s"),
    ("good_m", lambda c: c["cmps"]["temperature"].pop("exp_aft"), None, "test_expiry", "at 901 s"),
    ("good_e", cmp("line", "expire_after", 120, "components"), None, "test_expiry", "at 91 s"),
    ("good_e", cmp("last_caller", "expire_after", 3600, "components"), None, "test_expiry", "has no exp_aft"),
    ("good_m", cmp("child_lock", "ret", True), None, "test_controls", "published"),
    ("good_b", lambda c: c["cmps"]["light"].pop("ret"), None, "test_controls", "published"),
    ("good_m", cmp("child_lock", "cmd_t", "smart-blinds/lock/set"), None, "test_controls", "published"),
    ("good_m", None, wrong_command, "test_controls", "published"),
    ("good_m", None, wrong_control_state, "test_controls", "state 1"),
    ("good_m", None, wrong_event, "test_events", "event.smart_blinds_button_up"),
    ("good_m", cmp("button_up", "stat_t", "smart-blinds/button/event"), None, "test_events",
     "event.smart_blinds_button_up"),
]


@pytest.mark.parametrize("fixture,change_discovery,change_expected,test,text", CASES,
                         ids=[f"{c[0]}-{c[3]}-{n}" for n, c in enumerate(CASES)])
def test_broken_contract_fails(bench, fixture, change_discovery, change_expected, test, text):
    work = bench(fixture)
    if change_discovery:
        work.change_discovery(change_discovery)
    if change_expected:
        work.change_expected(change_expected)
    (work.folder / "test_contract.py").write_text(TEST_FILE, encoding="utf-8")

    result = subprocess.run(
        [sys.executable, "-m", "pytest", str(work.folder), "-q", "-p", "no:cacheprovider", "-k", test],
        capture_output=True, text=True, check=False,
    )
    output = result.stdout + result.stderr
    assert result.returncode == 1, output[-3000:]
    assert "FAILED" in output and f"test_contract.py::{test}[" in output, output[-3000:]
    assert text in output, output[-3000:]


def test_untouched_copy_passes(bench):
    """The control run: the same procedure without a change passes, so the failures above are real."""
    work = bench("good_m")
    (work.folder / "test_contract.py").write_text(TEST_FILE, encoding="utf-8")
    result = subprocess.run([sys.executable, "-m", "pytest", str(work.folder), "-q", "-p", "no:cacheprovider"],
                            capture_output=True, text=True, check=False)
    assert result.returncode == 0, (result.stdout + result.stderr)[-3000:]
    assert "12 passed" in result.stdout
