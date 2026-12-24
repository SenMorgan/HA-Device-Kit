"""DeviceContract.load: what a contract folder must look like."""

from __future__ import annotations

from pathlib import Path

import pytest

from hakit_contract.contract import ContractError, DeviceContract, find_contract_folders

FIXTURES = Path(__file__).parent / "fixtures"
REPO = Path(__file__).parents[2]


def test_load_replaces_the_serial_slot():
    contract = DeviceContract.load(FIXTURES / "good_m")
    assert "############" in contract.raw_payload
    assert "############" not in contract.payload
    assert contract.config["dev"]["sn"] == "0123456789ab"
    assert contract.discovery_topic == "homeassistant/device/smart_blinds/config"


def test_load_rejects_unknown_schema_version(bench):
    with pytest.raises(ContractError, match="kit_contract"):
        bench("good_m").change_expected(lambda e: e.update(kit_contract=2)).load()


def test_load_rejects_a_missing_file(bench):
    work = bench("good_m")
    (work.folder / "discovery.json").unlink()
    with pytest.raises(ContractError, match="discovery.json"):
        work.load()


def test_load_rejects_pretty_printed_discovery(bench):
    work = bench("good_m")
    (work.folder / "discovery.json").write_text('{\n "dev": {}\n}\n', encoding="utf-8")
    with pytest.raises(ContractError, match="one-line"):
        work.load()


def test_load_rejects_a_waiver_without_reason(bench):
    with pytest.raises(ContractError, match="reason"):
        bench("good_m").write_waivers([{"rule": "8.1", "reason": " "}]).load()


def test_long_option_names_are_abbreviated():
    contract = DeviceContract.load(FIXTURES / "good_e")
    assert contract.config["dev"]["ids"] == "front_doorbell"
    assert contract.components["line"]["exp_aft"] == 90
    assert contract.components["ring"]["p"] == "event"


def test_expire_after_per_entity_overrides_the_device_default():
    doorbell = DeviceContract.load(FIXTURES / "good_e")
    assert doorbell.default_expire_after is None
    assert doorbell.expire_after_of("line") == 90
    assert doorbell.expire_after_of("firmware") == 604800
    assert doorbell.expire_after_of("last_caller") is None
    blinds = DeviceContract.load(FIXTURES / "good_m")
    assert blinds.expire_after_of("temperature") == 900


def test_samples_default_to_the_json_state_topic():
    assert DeviceContract.load(FIXTURES / "good_m").samples()[0]["topic"] == "smart-blinds/state"
    assert DeviceContract.load(FIXTURES / "good_e").samples()[0]["topic"] == "front-doorbell/line/state"


def test_find_contract_folders_takes_the_folder_and_its_subfolders():
    assert [f.name for f in find_contract_folders(FIXTURES)] == ["good_b", "good_e", "good_m"]
    assert find_contract_folders(FIXTURES / "good_m") == [FIXTURES / "good_m"]


@pytest.mark.parametrize("fixture,source", [("good_m", "expected_m.json"), ("good_b", "expected_b.json")])
def test_fixture_payloads_are_the_ones_the_macros_emit(fixture, source):
    """The fixtures are copies of the files that pin the macro output in the native tests."""
    assert (FIXTURES / fixture / "discovery.json").read_bytes() == (REPO / "test/test_discovery" / source).read_bytes()
