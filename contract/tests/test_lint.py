"""The lint must stay silent on the good contracts and name the rule for each single defect."""

from __future__ import annotations

from pathlib import Path
import subprocess
import sys

import pytest

from hakit_contract.contract import DeviceContract
from hakit_contract.lint import findings, lint

FIXTURES = Path(__file__).parent / "fixtures"


def add_root(key, value):
    return lambda c: c.update({key: value})


def drop_root(key):
    return lambda c: c.pop(key)


def set_cmp(name, key, value):
    return lambda c: c["cmps"][name].update({key: value})


def drop_cmp(name, key):
    return lambda c: c["cmps"][name].pop(key)


def drop_cmps(name):
    return lambda c: c["cmps"].pop(name)


def set_dev(key, value):
    return lambda c: c["dev"].update({key: value})


def drop_o(key):
    return lambda c: c["o"].pop(key)


def set_long(name, key, value):
    """For the hand-written fixture, which uses the long option names."""
    return lambda c: c["components"][name].update({key: value})


def drop_expected(section, entity_id):
    return lambda e: e[section].pop(entity_id)


@pytest.mark.parametrize("name", ["good_m", "good_b", "good_e"])
def test_good_contracts_are_clean(name):
    assert lint(DeviceContract.load(FIXTURES / name)) == []


M_CASES = [
    (add_root("~", "x"), None, "6.2"),
    (add_root("qos", 0), None, "6.2"),
    (drop_root("avty_t"), None, "7.1"),
    (add_root("avty_t", "smart-blinds/status"), None, "7.1"),
    (set_cmp("temperature", "uniq_id", "temp"), None, "3.4"),
    (set_cmp("temperature", "def_ent_id", "sensor.t"), None, "3.5"),
    (drop_cmp("temperature", "exp_aft"), None, "7.3"),
    (set_cmp("temperature", "exp_aft", 600), None, "7.3"),
    (set_cmp("child_lock", "exp_aft", 900), None, "7.4"),
    (drop_cmp("temperature", "val_tpl"), None, "6.4"),
    (drop_cmp("child_lock", "stat_t"), None, "6.4"),
    (set_cmp("temperature", "ent_cat", "config"), None, "6.7"),
    (set_dev("sa", "Kitchen"), None, "6.5"),
    (set_dev("via_device", "hub"), None, "6.5"),
    (set_dev("ids", "blinds"), None, "3.2"),
    (set_cmp("child_lock", "ret", True), None, "5.2"),
    (set_cmp("restart", "ret", True), None, "5.4"),
    (set_cmp("cover", "ret", True), None, "5.4"),
    (set_cmp("button_up", "ret", True), None, "5.4"),
    (set_cmp("child_lock", "cmd_t", "/smart-blinds/child_lock/set"), None, "4.1"),
    (set_cmp("child_lock", "cmd_t", "smart-blinds/Child_lock/set"), None, "4.1"),
    (set_cmp("child_lock", "cmd_t", "blinds/child_lock/set"), None, "4.1"),
    (set_cmp("temperature", "~", "smart-blinds"), None, "6.2"),
    (set_cmp("temperature", "frc_upd", True), None, "7.6"),
    (set_cmp("temperature", "qos", 1), None, "5.5"),
    (set_cmp("temperature", "json_attr_t", "smart-blinds/attr"), None, "4.2"),
    (drop_cmps("restart_reason"), drop_expected("entities", "sensor.smart_blinds_restart_reason"), "8.1"),
    (drop_cmps("rssi"), drop_expected("entities", "sensor.smart_blinds_rssi"), "8.1"),
    (drop_cmps("uptime"), drop_expected("entities", "sensor.smart_blinds_uptime"), "8.2"),
    (drop_cmp("rssi", "en"), None, "8.1"),
    (drop_o("url"), None, "6.3"),
    (lambda c: c["dev"].pop("mdl"), None, "6.3"),
    (set_cmp("driver_status", "ops", ["ok", "overheated"]), None, "6.6"),
    (set_cmp("temperature", "stat_cla", "total"), None, None),      # not a rule of the kit: only HA judges it
]


@pytest.mark.parametrize("mutate,mutate_expected,rule", M_CASES)
def test_m_violation(bench, mutate, mutate_expected, rule):
    work = bench("good_m").change_discovery(mutate)
    if mutate_expected:
        work.change_expected(mutate_expected)
    found = lint(work.load())
    if rule is None:
        assert found == []
    else:
        assert len(found) == 1, found
        assert found[0].startswith(f"rule {rule}: "), found


def test_b_requires_ret_and_opt(bench):
    found = lint(bench("good_b").change_discovery(drop_cmp("light", "ret")).load())
    assert len(found) == 1 and found[0].startswith("rule 5.3: "), found
    found = lint(bench("good_b").change_discovery(set_cmp("interval", "opt", False)).load())
    assert len(found) == 1 and found[0].startswith("rule 5.3: "), found


def test_b_must_not_have_availability(bench):
    found = lint(bench("good_b").change_discovery(add_root("avty_t", "pool-thermometer/availability")).load())
    assert len(found) == 1 and found[0].startswith("rule 7.2: "), found


def test_b_requires_awake_ms(bench):
    work = bench("good_b").change_discovery(drop_cmps("awake_ms"))
    work.change_expected(drop_expected("entities", "sensor.pool_thermometer_awake_ms"))
    found = lint(work.load())
    assert len(found) == 1 and found[0].startswith("rule 8.3: "), found


def test_migrated_object_id_is_accepted_only_when_listed(bench):
    def forget(expected):
        del expected["migrated_object_ids"]["water_temperature"]

    found = lint(bench("good_b").change_expected(forget).load())
    assert len(found) == 1 and found[0].startswith("rule 3.5: "), found


def test_migrated_object_id_that_is_not_used_is_reported(bench):
    def invent(expected):
        expected["migrated_object_ids"]["awake_ms"] = "pool_monitor_awake"

    found = lint(bench("good_b").change_expected(invent).load())
    assert len(found) == 1 and found[0].startswith("rule 3.5: "), found


def test_uptime_must_not_take_an_old_object_id(bench):
    """EXPERIMENTS.md e6: the entity changed its meaning, so it must not continue an old history."""
    work = bench("good_m").change_discovery(set_cmp("uptime", "def_ent_id", "sensor.blinds_uptime"))

    def keep_old_id(expected):
        expected["migrated_object_ids"]["uptime"] = "blinds_uptime"
        expected["entities"]["sensor.blinds_uptime"] = expected["entities"].pop("sensor.smart_blinds_uptime")

    work.change_expected(keep_old_id)
    found = lint(work.load())
    assert len(found) == 1 and found[0].startswith("rule 12.1: "), found


def test_enum_sample_outside_ops_is_reported(bench):
    def bad_sample(expected):
        expected["state_samples"][0]["payload"] = expected["state_samples"][0]["payload"].replace("power_on", "cold")

    found = lint(bench("good_m").change_expected(bad_sample).load())
    assert len(found) == 1 and found[0].startswith("rule 6.6: ") and "cold" in found[0], found


def test_sample_that_omits_a_key_is_reported(bench):
    """Rule 4.2: every key is present in every message."""
    def drop_key(expected):
        expected["state_samples"][0]["payload"] = expected["state_samples"][0]["payload"].replace('"uptime":86400,', "")

    found = lint(bench("good_m").change_expected(drop_key).load())
    assert len(found) == 1 and found[0].startswith("rule 4.2: ") and "uptime" in found[0], found


# ---- expected.yaml and the payload must describe the same device ---------------------------

def test_component_missing_from_expected_is_reported(bench):
    found = lint(bench("good_m").change_expected(drop_expected("entities", "sensor.smart_blinds_temperature")).load())
    assert len(found) == 1 and found[0].startswith("contract: ") and "temperature" in found[0], found


def test_expected_entity_missing_from_payload_is_reported(bench):
    found = lint(bench("good_m").change_discovery(drop_cmps("window")).load())
    assert len(found) == 1 and found[0].startswith("contract: ") and "window" in found[0], found


def test_expected_entity_id_must_be_the_def_ent_id(bench):
    def rename(expected):
        expected["entities"]["sensor.smart_blinds_temp"] = expected["entities"].pop("sensor.smart_blinds_temperature")

    found = lint(bench("good_m").change_expected(rename).load())
    assert len(found) == 1 and found[0].startswith("contract: "), found


# ---- Tombstones (ruling 13) --------------------------------------------------------------

def test_tombstone_must_be_declared(bench):
    found = lint(bench("good_m").change_expected(lambda e: e.update(removed=[])).load())
    assert len(found) == 1 and found[0].startswith("rule 6.9: ") and "old_value" in found[0], found


def test_declared_tombstone_must_exist(bench):
    found = lint(bench("good_m").change_expected(lambda e: e["removed"].append("gone")).load())
    assert len(found) == 1 and found[0].startswith("rule 6.9: ") and "gone" in found[0], found


def test_tombstone_must_hold_only_the_platform(bench):
    found = lint(bench("good_m").change_discovery(set_cmp("old_value", "name", "Old")).load())
    assert len(found) == 1 and found[0].startswith("rule 6.9: "), found


# ---- Per-entity expire_after (ruling 13) -----------------------------------------------------

def test_per_entity_expire_after_is_checked(bench):
    found = lint(bench("good_e").change_discovery(set_long("line", "expire_after", 120)).load())
    assert len(found) == 1 and found[0].startswith("rule 7.3: ") and "90" in found[0], found


def test_entity_declared_without_expiry_must_not_have_one(bench):
    found = lint(bench("good_e").change_discovery(set_long("last_caller", "expire_after", 60)).load())
    assert len(found) == 1 and found[0].startswith("rule 7.3: "), found


def test_per_entity_override_on_a_class_m_device(bench):
    def override(expected):
        expected["entities"]["sensor.smart_blinds_temperature"]["expire_after"] = 3600

    work = bench("good_m").change_expected(override).change_discovery(set_cmp("temperature", "exp_aft", 3600))
    assert lint(work.load()) == []


# ---- Waivers (ruling 13) -----------------------------------------------------------------

def test_without_waivers_the_class_e_fixture_has_two_findings(bench):
    work = bench("good_e")
    (work.folder / "lint_waivers.yaml").unlink()
    found = lint(work.load())
    assert sorted(f.split(":")[0] for f in found) == ["rule 8.1", "rule 8.1"], found


def test_waiver_that_matches_nothing_fails_the_lint(bench):
    found = lint(bench("good_m").write_waivers([{"rule": "8.1", "contains": "rssi", "reason": "wired"}]).load())
    assert len(found) == 1 and found[0].startswith("waiver: ") and "8.1" in found[0], found


def test_waiver_removes_only_the_findings_it_names(bench):
    work = bench("good_m").change_discovery(drop_cmps("rssi"))
    work.change_discovery(set_dev("sa", "Kitchen"))
    work.change_expected(drop_expected("entities", "sensor.smart_blinds_rssi"))
    work.write_waivers([{"rule": "8.1", "contains": "rssi", "reason": "wired"}])
    contract = work.load()
    assert len(findings(contract)) == 2
    found = lint(contract)
    assert len(found) == 1 and found[0].startswith("rule 6.5: "), found


def test_structural_findings_cannot_be_waived(bench):
    work = bench("good_m").change_discovery(drop_cmps("window"))
    work.write_waivers([{"rule": "contract", "reason": "do not look"}])
    found = lint(work.load())
    assert any(f.startswith("contract: ") for f in found), found


# ---- Command line --------------------------------------------------------------------------

def run_cli(*folders):
    return subprocess.run([sys.executable, "-m", "hakit_contract.lint", *map(str, folders)],
                          capture_output=True, text=True, check=False)


def test_cli_exit_codes(bench):
    clean = run_cli(FIXTURES / "good_m", FIXTURES / "good_e")
    assert clean.returncode == 0, clean.stdout + clean.stderr
    broken = bench("good_m").change_discovery(set_dev("sa", "Kitchen"))
    result = run_cli(FIXTURES / "good_b", broken.folder)
    assert result.returncode == 1
    assert "rule 6.5" in result.stdout
    assert run_cli(FIXTURES / "nothing_here").returncode == 2


def test_lint_needs_neither_home_assistant_nor_pytest():
    code = ("import sys, hakit_contract.lint, hakit_contract.contract;"
            "bad = [m for m in sys.modules if m.split('.')[0] in ('homeassistant', 'pytest', 'pytest_homeassistant')];"
            "sys.exit(1 if bad else 0)")
    assert subprocess.run([sys.executable, "-c", code], check=False).returncode == 0
