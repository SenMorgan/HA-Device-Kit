"""The contract tests every device runs. A project's test_contract.py holds one line:

    from hakit_contract.standard_tests import *  # noqa: F403

Each test runs once per contract folder (the folder of that file and its subfolders that hold
an expected.yaml) on real Home Assistant core code, without a broker.
"""

from __future__ import annotations

import json
import re
from typing import Any

from .contract import DeviceContract
from .ha import HaDevice
from .lint import lint

__all__ = [
    "test_lint_clean",
    "test_entities_created_exactly",
    "test_entity_metadata",
    "test_state_samples",
    "test_null_gives_unknown",
    "test_availability",
    "test_expiry",
    "test_discovery_change_then_state",
    "test_same_payload_is_ignored",
    "test_controls",
    "test_events",
    "test_remove_device",
]

UNAVAILABLE = "unavailable"
UNKNOWN = "unknown"
RETAINED_COMMAND = {"switch", "light", "number", "select", "text"}
_PLAIN_TEMPLATE = re.compile(r"\{\{\s*value_json\.([A-Za-z_][A-Za-z0-9_]*)\s*\}\}")


# ---- Helpers ---------------------------------------------------------------------------------

def _enabled(contract: DeviceContract, entity_id: str) -> bool:
    return contract.all_expected()[entity_id].get("enabled", True) is not False


def _component(contract: DeviceContract, entity_id: str) -> dict[str, Any]:
    return contract.components[contract.all_expected()[entity_id]["key"]]


def _expiring(contract: DeviceContract) -> dict[str, int]:
    """entity id -> exp_aft, for every enabled sensor and binary_sensor that expires."""
    out: dict[str, int] = {}
    for entity_id, entry in contract.expected["entities"].items():
        seconds = contract.expire_after_of(entry["key"])
        if seconds is not None and _enabled(contract, entity_id):
            out[entity_id] = seconds
    return out


def _fed(contract: DeviceContract) -> set[str]:
    """Entities that get a real value from the state samples."""
    return {
        entity_id
        for sample in contract.samples()
        for entity_id, value in sample["expect"].items()
        if value not in (UNAVAILABLE, UNKNOWN)
    }


async def _online(device: HaDevice) -> None:
    if device.contract.device_class == "M":
        await device.publish(device.contract.availability_topic, "online")


async def _start(device: HaDevice) -> None:
    await device.discover()
    await _online(device)


async def _send_samples(device: HaDevice) -> dict[str, str]:
    """Deliver every state sample in order; return the states expected after the last one."""
    final: dict[str, str] = {}
    for sample in device.contract.samples():
        await device.publish(sample["topic"], sample["payload"])
        final.update(sample["expect"])
    return final


def _states(device: HaDevice) -> dict[str, str | None]:
    return {entity_id: device.state(entity_id) for entity_id in device.contract.all_expected()}


def _control_topic(contract: DeviceContract, key: str, entry: dict[str, Any], default_suffix: str, name: str) -> str:
    return entry.get(name) or f"{contract.slug}/{key}/{default_suffix}"


# ---- The tests -----------------------------------------------------------------------------------

async def test_lint_clean(contract: DeviceContract) -> None:
    assert lint(contract) == []


async def test_entities_created_exactly(ha_device: HaDevice) -> None:
    """The device creates the listed entities and nothing else; tombstones create nothing."""
    contract = ha_device.contract
    await ha_device.discover()
    expected = set(contract.all_expected())
    created = ha_device.entity_ids()
    assert created == expected, (
        f"unexpected: {sorted(created - expected)}, missing: {sorted(expected - created)}"
    )
    assert not [entity_id for entity_id in created if re.search(r"_\d+$", entity_id.split(".", 1)[1])
                and entity_id not in expected]
    for entity_id, entry in contract.all_expected().items():
        assert ha_device.unique_id(entity_id) == f"{contract.device_id}_{entry['key']}", entity_id
    for key in contract.removed:
        assert not [e for e in created if ha_device.unique_id(e) == f"{contract.device_id}_{key}"], key


async def test_entity_metadata(ha_device: HaDevice) -> None:
    """Device class, unit, state class, category, enabled-by-default and name, as far as listed."""
    contract = ha_device.contract
    await _start(ha_device)
    await _send_samples(ha_device)

    device = ha_device.device_entry()
    assert device is not None
    wanted_device = contract.expected.get("device") or {}
    for field in ("name", "manufacturer", "model"):
        if field in wanted_device:
            assert getattr(device, field) == wanted_device[field], f"device {field}"

    for entity_id, entry in contract.all_expected().items():
        registry = ha_device.registry_entry(entity_id)
        assert registry is not None, entity_id
        if "device_class" in entry:
            assert registry.original_device_class == entry["device_class"], f"{entity_id} device_class"
        if "unit" in entry:
            assert registry.unit_of_measurement == entry["unit"], f"{entity_id} unit"
        if "state_class" in entry:
            assert (registry.capabilities or {}).get("state_class") == entry["state_class"], f"{entity_id} state_class"
        if "category" in entry:
            category = None if registry.entity_category is None else registry.entity_category.value
            assert category == entry["category"], f"{entity_id} category"
        enabled = entry.get("enabled", True) is not False
        assert (registry.disabled_by is None) == enabled, f"{entity_id} enabled by default"
        if not enabled:
            assert ha_device.state(entity_id) is None, f"{entity_id} is disabled and must have no state"
        elif "friendly_name" in entry:
            assert ha_device.attributes(entity_id).get("friendly_name") == entry["friendly_name"], entity_id


async def test_state_samples(ha_device: HaDevice) -> None:
    await _start(ha_device)
    for number, sample in enumerate(ha_device.contract.samples(), start=1):
        await ha_device.publish(sample["topic"], sample["payload"])
        for entity_id, value in sample["expect"].items():
            assert ha_device.state(entity_id) == value, f"sample {number}: {entity_id}"


async def test_null_gives_unknown(ha_device: HaDevice) -> None:
    """A null in the JSON state document shows as "unknown" and disturbs no other entity (rule 4.2).

    Covers every enabled sensor and binary_sensor whose template is the plain
    {{ value_json.<key> }}; a computed template (uptime) has its own behaviour.
    """
    contract = ha_device.contract
    base = next((s for s in contract.samples() if s["topic"] == contract.state_topic), None)
    if base is None:
        return
    await _start(ha_device)
    document = json.loads(base["payload"])
    for entity_id in contract.expected["entities"]:
        component = _component(contract, entity_id)
        match = _PLAIN_TEMPLATE.fullmatch(component.get("val_tpl", ""))
        if not match or "stat_t" in component or not _enabled(contract, entity_id):
            continue
        name = match.group(1)
        if document.get(name) is None:
            continue
        await ha_device.publish(base["topic"], base["payload"])
        before = _states(ha_device)
        await ha_device.publish(base["topic"], json.dumps({**document, name: None}, separators=(",", ":")))
        after = _states(ha_device)
        assert after[entity_id] == UNKNOWN, f"{entity_id} with null"
        changed = {other for other in before if other != entity_id and before[other] != after[other]}
        assert not changed, f"null in '{name}' also changed {sorted(changed)}"


async def test_availability(ha_device: HaDevice) -> None:
    """M: unavailable until "online" and after "offline". B and E: never unavailable once fed."""
    contract = ha_device.contract
    await ha_device.discover()
    live = [entity_id for entity_id in contract.all_expected() if _enabled(contract, entity_id)]

    if contract.device_class == "M":
        for entity_id in live:
            assert ha_device.state(entity_id) == UNAVAILABLE, f"{entity_id} before online"
        await _online(ha_device)
        final = await _send_samples(ha_device)
        for entity_id, value in final.items():
            assert ha_device.state(entity_id) == value, f"{entity_id} after online"
        for entity_id in live:
            if entity_id not in _expiring(contract) or entity_id in final:
                assert ha_device.state(entity_id) != UNAVAILABLE, f"{entity_id} after online"
        await ha_device.publish(contract.availability_topic, "offline")
        for entity_id in live:
            assert ha_device.state(entity_id) == UNAVAILABLE, f"{entity_id} after offline"
        return

    final = await _send_samples(ha_device)
    for entity_id in live:
        # A sensor with exp_aft is unavailable until its first value: only the fed ones are judged.
        if entity_id in _expiring(contract) and entity_id not in final:
            continue
        assert ha_device.state(entity_id) != UNAVAILABLE, entity_id


async def test_expiry(ha_device: HaDevice) -> None:
    """Each sensor with exp_aft keeps its value until one second before the limit and is
    unavailable one second after it; sensors without it never expire; new values restore all."""
    contract = ha_device.contract
    fed = _fed(contract)
    expiring = {entity_id: seconds for entity_id, seconds in _expiring(contract).items() if entity_id in fed}
    never = [
        entity_id for entity_id, entry in contract.expected["entities"].items()
        if entity_id in fed and contract.expire_after_of(entry["key"]) is None
    ]
    await _start(ha_device)
    final = await _send_samples(ha_device)
    if not expiring:
        return

    elapsed = 0
    for limit in sorted(set(expiring.values())):
        await ha_device.advance(limit - 1 - elapsed)
        for entity_id, seconds in expiring.items():
            if seconds >= limit:
                assert ha_device.state(entity_id) == final[entity_id], f"{entity_id} at {limit - 1} s"
        await ha_device.advance(2)
        elapsed = limit + 1
        for entity_id, seconds in expiring.items():
            if seconds <= limit:
                assert ha_device.state(entity_id) == UNAVAILABLE, f"{entity_id} at {limit + 1} s"
            else:
                assert ha_device.state(entity_id) == final[entity_id], f"{entity_id} at {limit + 1} s"
    for entity_id in never:
        assert ha_device.state(entity_id) == final[entity_id], f"{entity_id} has no exp_aft"

    await _send_samples(ha_device)
    for entity_id in expiring:
        assert ha_device.state(entity_id) == final[entity_id], f"{entity_id} after a new value"


async def test_discovery_change_then_state(ha_device: HaDevice) -> None:
    """A changed discovery marks the sensors unavailable; the state that follows restores them (rule 6.10)."""
    contract = ha_device.contract
    await _start(ha_device)
    final = await _send_samples(ha_device)

    config = json.loads(contract.payload)
    for block in ("dev", "device", "o", "origin"):
        for name in ("sw", "sw_version"):
            if isinstance(config.get(block), dict) and name in config[block]:
                config[block][name] = str(config[block][name]) + "-changed"
    changed = json.dumps(config, separators=(",", ":"), ensure_ascii=False)
    assert changed != contract.payload, "the payload has no version to change"
    await ha_device.discover(changed)
    await _online(ha_device)
    await _send_samples(ha_device)

    assert ha_device.entity_ids() == set(contract.all_expected())
    for entity_id, value in final.items():
        assert ha_device.state(entity_id) == value, entity_id


async def test_same_payload_is_ignored(ha_device: HaDevice) -> None:
    await _start(ha_device)
    await _send_samples(ha_device)
    before = _states(ha_device)
    await ha_device.discover()
    assert _states(ha_device) == before


async def test_controls(ha_device: HaDevice) -> None:
    """State payloads set the entity; service calls publish the command with the right retain flag."""
    contract = ha_device.contract
    await _start(ha_device)
    for entity_id, entry in contract.expected["controls"].items():
        key = entry["key"]
        platform = entity_id.split(".", 1)[0]
        for number, state in enumerate(entry.get("states") or [], start=1):
            topic = _control_topic(contract, key, state, "state", "topic")
            await ha_device.publish(topic, str(state["payload"]), retain=bool(state.get("retained", False)))
            assert ha_device.state(entity_id) == str(state["expect"]), f"{entity_id} state {number}"
        retain = contract.device_class != "M" and platform in RETAINED_COMMAND
        for command in entry.get("commands") or []:
            topic = _control_topic(contract, key, command, "set", "expect_topic")
            sent_before = len(ha_device.published(topic))
            await ha_device.call(command["service"], entity_id, **(command.get("data") or {}))
            sent = ha_device.published(topic)[sent_before:]
            assert sent == [(str(command["expect_payload"]), 0, retain)], (
                f"{entity_id}: {command['service']} published {sent} on {topic}"
            )


async def test_events(ha_device: HaDevice) -> None:
    """A press sets event_type; the same message replayed as retained is ignored (rule 5.4)."""
    contract = ha_device.contract
    await _start(ha_device)
    for entity_id, entry in contract.expected["events"].items():
        topic = entry.get("topic") or f"{contract.slug}/{entry['key']}/event"
        for sample in entry.get("samples") or []:
            await ha_device.publish(topic, sample["payload"])
            assert ha_device.attributes(entity_id).get("event_type") == sample["expect_event_type"], entity_id
            fired_at = ha_device.state(entity_id)
            assert fired_at not in (None, UNKNOWN, UNAVAILABLE), entity_id
            await ha_device.advance(5)
            await ha_device.publish(topic, sample["payload"], retain=True)
            assert ha_device.state(entity_id) == fired_at, f"{entity_id} fired on a retained message"


async def test_remove_device(ha_device: HaDevice) -> None:
    await _start(ha_device)
    assert ha_device.device_entry() is not None
    await ha_device.remove()
    assert ha_device.entity_ids() == set()
    assert ha_device.device_entry() is None
    for entity_id in ha_device.contract.all_expected():
        assert ha_device.registry_entry(entity_id) is None, entity_id
