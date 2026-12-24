"""A device contract: the discovery payload a firmware sends and what Home Assistant must make of it.

Imports nothing from Home Assistant or pytest, so the lint runs on any Python with PyYAML.
"""

from __future__ import annotations

from dataclasses import dataclass, field
import json
from pathlib import Path
from typing import Any

import yaml

SCHEMA_VERSION = 1
SERIAL_SLOT = "############"
TEST_SERIAL = "0123456789ab"

DISCOVERY_FILE = "discovery.json"
EXPECTED_FILE = "expected.yaml"
WAIVERS_FILE = "lint_waivers.yaml"

# Long option names a hand-written payload may use, and the abbreviation the lint works with.
ABBREVIATIONS = {
    "device": "dev",
    "origin": "o",
    "components": "cmps",
    "availability_topic": "avty_t",
    "state_topic": "stat_t",
    "command_topic": "cmd_t",
    "platform": "p",
    "unique_id": "uniq_id",
    "default_entity_id": "def_ent_id",
    "value_template": "val_tpl",
    "expire_after": "exp_aft",
    "entity_category": "ent_cat",
    "device_class": "dev_cla",
    "state_class": "stat_cla",
    "unit_of_measurement": "unit_of_meas",
    "options": "ops",
    "retain": "ret",
    "optimistic": "opt",
    "enabled_by_default": "en",
    "force_update": "frc_upd",
    "json_attributes_topic": "json_attr_t",
    "json_attributes_template": "json_attr_tpl",
    "identifiers": "ids",
    "manufacturer": "mf",
    "model": "mdl",
    "sw_version": "sw",
    "hw_version": "hw",
    "serial_number": "sn",
    "suggested_area": "sa",
    "support_url": "url",
    "event_types": "evt_typ",
    "position_topic": "pos_t",
    "set_position_topic": "set_pos_t",
}


class ContractError(Exception):
    """The contract folder cannot be used at all (missing file, wrong schema, bad JSON)."""


def _abbreviate(value: Any) -> Any:
    if isinstance(value, dict):
        return {ABBREVIATIONS.get(key, key): _abbreviate(item) for key, item in value.items()}
    if isinstance(value, list):
        return [_abbreviate(item) for item in value]
    return value


def _is_none(value: Any) -> bool:
    return value is None or (isinstance(value, str) and value.lower() == "none")


@dataclass
class Waiver:
    rule: str
    reason: str
    contains: str = ""


@dataclass
class DeviceContract:
    """discovery.json + expected.yaml (+ lint_waivers.yaml) of one contract folder."""

    folder: Path
    raw_payload: str                    # the bytes of discovery.json without the final line feed
    payload: str                        # the same with the serial slot filled in
    config: dict[str, Any]              # the payload parsed, option names abbreviated
    expected: dict[str, Any]
    waivers: list[Waiver] = field(default_factory=list)

    @classmethod
    def load(cls, folder: Path | str) -> DeviceContract:
        folder = Path(folder)
        discovery_path = folder / DISCOVERY_FILE
        expected_path = folder / EXPECTED_FILE
        for path in (discovery_path, expected_path):
            if not path.is_file():
                raise ContractError(f"{path} does not exist")

        raw = discovery_path.read_bytes().decode("utf-8")
        if raw.endswith("\n"):
            raw = raw[:-1]
        if "\n" in raw or "\r" in raw:
            raise ContractError(f"{discovery_path} must be the one-line payload the firmware sends")
        payload = raw.replace(SERIAL_SLOT, TEST_SERIAL)
        try:
            config = json.loads(payload)
        except json.JSONDecodeError as error:
            raise ContractError(f"{discovery_path} is not valid JSON: {error}") from error
        if not isinstance(config, dict):
            raise ContractError(f"{discovery_path} must hold a JSON object")

        expected = yaml.safe_load(expected_path.read_text(encoding="utf-8"))
        if not isinstance(expected, dict):
            raise ContractError(f"{expected_path} must hold a mapping")
        version = expected.get("kit_contract")
        if version != SCHEMA_VERSION:
            raise ContractError(
                f"{expected_path}: kit_contract is {version!r}, this harness reads version {SCHEMA_VERSION}"
            )
        for name in ("device_class", "slug", "device_id"):
            if not isinstance(expected.get(name), str):
                raise ContractError(f"{expected_path}: '{name}' is missing")
        if expected["device_class"] not in ("M", "B", "E"):
            raise ContractError(f"{expected_path}: device_class must be M, B or E")
        for name in ("entities", "controls", "events", "migrated_object_ids"):
            if not isinstance(expected.setdefault(name, {}) or {}, dict):
                raise ContractError(f"{expected_path}: '{name}' must be a mapping")
            expected[name] = expected[name] or {}
        for name in ("state_samples", "removed"):
            if not isinstance(expected.setdefault(name, []) or [], list):
                raise ContractError(f"{expected_path}: '{name}' must be a list")
            expected[name] = expected[name] or []

        waivers: list[Waiver] = []
        waivers_path = folder / WAIVERS_FILE
        if waivers_path.is_file():
            document = yaml.safe_load(waivers_path.read_text(encoding="utf-8")) or {}
            entries = document.get("waivers") if isinstance(document, dict) else None
            if not isinstance(entries, list):
                raise ContractError(f"{waivers_path} must hold a list under 'waivers'")
            for entry in entries:
                if not isinstance(entry, dict) or not str(entry.get("rule", "")).strip() \
                        or not str(entry.get("reason", "")).strip():
                    raise ContractError(f"{waivers_path}: every waiver needs 'rule' and a 'reason'")
                waivers.append(Waiver(str(entry["rule"]).strip(), str(entry["reason"]).strip(),
                                      str(entry.get("contains", ""))))

        return cls(folder, raw, payload, _abbreviate(config), expected, waivers)

    # ---- What expected.yaml says ---------------------------------------------------------

    @property
    def device_class(self) -> str:
        return self.expected["device_class"]

    @property
    def slug(self) -> str:
        return self.expected["slug"]

    @property
    def device_id(self) -> str:
        return self.expected["device_id"]

    @property
    def discovery_topic(self) -> str:
        return f"homeassistant/device/{self.device_id}/config"

    @property
    def state_topic(self) -> str:
        return f"{self.slug}/state"

    @property
    def availability_topic(self) -> str:
        return f"{self.slug}/availability"

    @property
    def default_expire_after(self) -> int | None:
        value = self.expected.get("expire_after")
        return None if _is_none(value) else int(value)

    @property
    def removed(self) -> list[str]:
        """Keys of tombstones: components that an earlier firmware had (HA_REMOVED)."""
        return [str(key) for key in self.expected["removed"]]

    @property
    def components(self) -> dict[str, dict[str, Any]]:
        cmps = self.config.get("cmps")
        return cmps if isinstance(cmps, dict) else {}

    def all_expected(self) -> dict[str, dict[str, Any]]:
        """entity id -> its entry, over entities, controls and events."""
        merged: dict[str, dict[str, Any]] = {}
        for section in ("entities", "controls", "events"):
            for entity_id, entry in self.expected[section].items():
                merged[entity_id] = entry or {}
        return merged

    def entity_id_of(self, key: str) -> str | None:
        for entity_id, entry in self.all_expected().items():
            if entry.get("key") == key:
                return entity_id
        return None

    def expire_after_of(self, key: str) -> int | None:
        """Expected exp_aft of the sensor with this key: its own entry wins over the device default."""
        entity_id = self.entity_id_of(key)
        entry = self.all_expected().get(entity_id, {}) if entity_id else {}
        if "expire_after" in entry:
            value = entry["expire_after"]
            return None if _is_none(value) else int(value)
        return self.default_expire_after

    def samples(self) -> list[dict[str, Any]]:
        """state_samples with the topic filled in (default: the JSON state topic)."""
        return [
            {"topic": sample.get("topic", self.state_topic), "payload": str(sample["payload"]),
             "expect": {key: str(value) for key, value in (sample.get("expect") or {}).items()}}
            for sample in self.expected["state_samples"]
        ]


def find_contract_folders(start: Path | str) -> list[Path]:
    """The folder itself if it is a contract, then every direct subfolder that is one."""
    start = Path(start)
    folders = [start] if (start / EXPECTED_FILE).is_file() else []
    folders += sorted(child for child in start.iterdir() if child.is_dir() and (child / EXPECTED_FILE).is_file())
    return folders
