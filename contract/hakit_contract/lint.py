"""Static check of a device contract against docs/RULES.md. Needs no Home Assistant.

    python -m hakit_contract.lint <contract folder> [<contract folder> ...]

Exit code 0: clean. 1: findings. 2: a folder is not a contract at all.

Every finding starts with "rule <number>: ". Findings that start with "contract: " mean that
expected.yaml and discovery.json do not describe the same device; they cannot be waived.
A waiver in lint_waivers.yaml (rule, reason, optional "contains" text) removes the findings of
that rule; a waiver that matches nothing is itself a finding, so stale waivers do not pile up.
"""

from __future__ import annotations

import json
import re
import sys
from typing import Any

from .contract import ContractError, DeviceContract

ROOT_KEYS = {"dev", "o", "cmps", "avty_t", "stat_t"}
EXPIRING = {"sensor", "binary_sensor"}
RETAINED_COMMAND = {"switch", "light", "number", "select", "text"}     # rule 5.3
NEVER_RETAINED = {"button", "cover", "event"}                          # rule 5.4
STATELESS = {"button"}
UNWAIVABLE = ("contract", "waiver")

_VALUE_JSON = re.compile(r"value_json\.([A-Za-z_][A-Za-z0-9_]*)")
_SLUG = re.compile(r"[a-z0-9]+(-[a-z0-9]+)*")


def _is_topic_key(key: str) -> bool:
    return key.endswith("_t")


def _is_tombstone(component: Any) -> bool:
    return isinstance(component, dict) and set(component) == {"p"}


def _contains_key(value: Any, wanted: str) -> bool:
    if isinstance(value, dict):
        return any(key == wanted or _contains_key(item, wanted) for key, item in value.items())
    if isinstance(value, list):
        return any(_contains_key(item, wanted) for item in value)
    return False


def findings(contract: DeviceContract) -> list[str]:
    """Every rule violation, before waivers are applied."""
    out: list[str] = []
    config = contract.config
    cls = contract.device_class
    slug = contract.slug
    device_id = contract.device_id
    migrated = {str(k): str(v) for k, v in contract.expected["migrated_object_ids"].items()}
    removed = set(contract.removed)
    wrong_entity_id: set[str] = set()

    def add(rule: str, text: str) -> None:
        out.append(f"{rule}: {text}" if rule in UNWAIVABLE else f"rule {rule}: {text}")

    # ---- Names (rule 3) ----------------------------------------------------------------------
    if not _SLUG.fullmatch(slug):
        add("3.1", f"slug '{slug}' is not kebab-case")
    if device_id != slug.replace("-", "_"):
        add("3.2", f"device_id '{device_id}' is not the slug '{slug}' in snake_case")

    # ---- Root (rule 6.2) -----------------------------------------------------------------------
    for key in config:
        if key not in ROOT_KEYS:
            add("6.2", f"root key '{key}' is not allowed (only dev, o, cmps, avty_t, stat_t)")
    for name in ("dev", "o", "cmps"):
        if not isinstance(config.get(name), dict):
            add("6.2", f"root key '{name}' is missing")
    dev = config.get("dev") if isinstance(config.get("dev"), dict) else {}
    origin = config.get("o") if isinstance(config.get("o"), dict) else {}
    components = contract.components

    for where, block in (("dev", dev), ("o", origin)):
        if _contains_key(block, "~"):
            add("6.2", f"'~' is used in {where}")

    # ---- Device and origin (rules 6.3, 6.5, 3.2) -------------------------------------------------
    if config.get("dev") is not None:
        for key in ("ids", "name", "mf", "mdl", "sw"):
            if key not in dev:
                add("6.3", f"dev has no '{key}'")
        if "ids" in dev and dev["ids"] != device_id and dev["ids"] != [device_id]:
            add("3.2", f"dev.ids is {dev['ids']!r}, expected '{device_id}'")
        for key in ("sa", "via_device"):
            if key in dev:
                add("6.5", f"dev.{key} must not be set")
    if config.get("o") is not None:
        for key in ("name", "sw", "url"):
            if key not in origin:
                add("6.3", f"o has no '{key}'")

    # ---- Availability (rules 7.1, 7.2) ----------------------------------------------------------
    if cls == "M":
        if "avty_t" not in config:
            add("7.1", "a class M device needs avty_t in the root")
        elif config["avty_t"] != contract.availability_topic:
            add("7.1", f"avty_t is '{config['avty_t']}', expected '{contract.availability_topic}'")
    elif "avty_t" in config:
        add("7.2", f"a class {cls} device must not have an availability topic")

    def check_topic(where: str, value: Any) -> None:
        if not isinstance(value, str) or not value.startswith(slug + "/") or value != value.lower():
            add("4.1", f"{where} is {value!r}: topics start with '{slug}/', lower case, no leading '/'")

    if "stat_t" in config:
        check_topic("stat_t", config["stat_t"])
    shared_state_topic = config.get("stat_t")

    # ---- Components -------------------------------------------------------------------------------
    for key, component in components.items():
        where = f"cmps.{key}"
        if not isinstance(component, dict) or "p" not in component:
            add("6.2", f"{where} has no platform 'p'")
            continue
        if key in removed or _is_tombstone(component):
            if key not in removed:
                add("6.9", f"{where} is a tombstone that expected.yaml does not list under 'removed'")
            elif not _is_tombstone(component):
                add("6.9", f"{where} is listed under 'removed' and must hold only its platform")
            continue

        platform = component["p"]
        if _contains_key(component, "~"):
            add("6.2", f"'~' is used in {where}")

        if component.get("uniq_id") != f"{device_id}_{key}":
            add("3.4", f"{where}: uniq_id is {component.get('uniq_id')!r}, expected '{device_id}_{key}'")
        object_id = migrated.get(key, f"{device_id}_{key}")
        if component.get("def_ent_id") != f"{platform}.{object_id}":
            hint = "" if key in migrated else " (an id kept from an old firmware is listed in migrated_object_ids)"
            add("3.5", f"{where}: def_ent_id is {component.get('def_ent_id')!r}, expected '{platform}.{object_id}'{hint}")
            wrong_entity_id.add(key)
        if key == "uptime" and key in migrated:
            add("12.1", f"{where}: uptime changed its meaning and must not take over an old entity id")

        for name, value in component.items():
            if _is_topic_key(name):
                check_topic(f"{where}.{name}", value)

        if platform in EXPIRING:
            wanted = contract.expire_after_of(key)
            if component.get("exp_aft") != wanted:
                add("7.3", f"{where}: exp_aft is {component.get('exp_aft')!r}, expected {wanted!r}")
            if component.get("ent_cat") == "config":
                add("6.7", f"{where}: a {platform} cannot have the 'config' category")
        elif "exp_aft" in component:
            add("7.4", f"{where}: only sensor and binary_sensor have exp_aft")

        if platform not in STATELESS and "val_tpl" not in component and "stat_t" not in component:
            add("6.4", f"{where} reads a state and needs its own val_tpl or its own stat_t")

        if "frc_upd" in component:
            add("7.6", f"{where}: frc_upd is not used")
        if "qos" in component:
            add("5.5", f"{where}: qos is not set per component")
        if "json_attr_t" in component or "json_attr_tpl" in component:
            add("4.2", f"{where}: attributes are not used; every value is its own entity")

        if platform in NEVER_RETAINED:
            if "ret" in component:
                add("5.4", f"{where}: a {platform} command is never retained")
        elif cls == "M":
            if "ret" in component or "opt" in component:
                add("5.2", f"{where}: a class M device does not use retained or optimistic commands")
        elif platform in RETAINED_COMMAND:
            if component.get("ret") is not True or component.get("opt") is not True:
                add("5.3", f"{where}: a class {cls} {platform} needs \"ret\": true and \"opt\": true")

    for key in sorted(removed - set(components)):
        add("6.9", f"'{key}' is listed under 'removed' but the payload has no such component")
    for key in sorted(set(migrated) - {k for k in components if k not in removed}):
        add("3.5", f"migrated_object_ids lists '{key}', which the payload does not have")
    for key, object_id in migrated.items():
        if key in components and object_id == f"{device_id}_{key}":
            add("3.5", f"migrated_object_ids lists '{key}' with its default object id")

    live = {key: c for key, c in components.items()
            if isinstance(c, dict) and "p" in c and key not in removed and not _is_tombstone(c)}

    # ---- Diagnostics (rule 8) ----------------------------------------------------------------------
    for key in ("rssi", "restart_reason"):
        if key not in live:
            add("8.1", f"the diagnostic '{key}' is missing")
    if "rssi" in live and live["rssi"].get("en") is not False:
        add("8.1", "rssi must be disabled by default (\"en\": false)")
    if cls == "M" and "uptime" not in live:
        add("8.2", "a class M device needs the diagnostic 'uptime'")
    if cls == "B" and "awake_ms" not in live:
        add("8.3", "a class B device needs the diagnostic 'awake_ms'")

    # ---- expected.yaml describes the same components ---------------------------------------------------
    listed: dict[str, str] = {}
    for entity_id, entry in contract.all_expected().items():
        key = entry.get("key")
        if not isinstance(key, str):
            add("contract", f"{entity_id} has no 'key' in expected.yaml")
            continue
        if key in listed:
            add("contract", f"key '{key}' is listed twice in expected.yaml")
        listed[key] = entity_id
        if key not in live:
            add("contract", f"{entity_id}: the payload has no component '{key}'")
            continue
        wanted_id = f"{live[key]['p']}.{migrated.get(key, f'{device_id}_{key}')}"
        if entity_id != wanted_id and key not in wrong_entity_id:
            add("contract", f"expected.yaml lists '{entity_id}' for the component '{key}', whose entity id is '{wanted_id}'")
    for key in live:
        if key not in listed:
            add("contract", f"cmps.{key} is not listed in expected.yaml (entities, controls or events)")

    # ---- Samples (rules 4.2, 6.6) ------------------------------------------------------------------------
    json_keys: dict[str, str] = {}          # value_json key -> component key, on the shared state topic
    for key, component in live.items():
        if "stat_t" not in component and isinstance(component.get("val_tpl"), str):
            for name in _VALUE_JSON.findall(component["val_tpl"]):
                json_keys[name] = key
    for number, sample in enumerate(contract.samples(), start=1):
        topic, payload = sample["topic"], sample["payload"]
        if topic == shared_state_topic and shared_state_topic is not None:
            try:
                document = json.loads(payload)
            except json.JSONDecodeError:
                document = None
            if not isinstance(document, dict):
                add("contract", f"state sample {number} is not a JSON object")
                continue
            for name in json_keys:
                if name not in document:
                    add("4.2", f"state sample {number} has no '{name}': every key is present in every message")
            for name, key in json_keys.items():
                ops = live[key].get("ops")
                value = document.get(name)
                if isinstance(ops, list) and value is not None and value not in ops:
                    add("6.6", f"state sample {number}: '{value}' is not one of the options of '{key}'")
        else:
            for key, component in live.items():
                ops = component.get("ops")
                if component.get("stat_t") == topic and isinstance(ops, list) and "val_tpl" not in component \
                        and payload not in ops:
                    add("6.6", f"state sample {number}: '{payload}' is not one of the options of '{key}'")
    return out


def _rule_of(finding: str) -> str:
    head = finding.split(":", 1)[0]
    return head[5:] if head.startswith("rule ") else head


def lint(contract: DeviceContract) -> list[str]:
    """Rule violations that no waiver covers, plus one finding per waiver that matched nothing."""
    remaining = findings(contract)
    out: list[str] = []
    for waiver in contract.waivers:
        if waiver.rule in UNWAIVABLE:
            out.append(f"waiver: '{waiver.rule}' findings cannot be waived")
            continue
        matched = [f for f in remaining if _rule_of(f) == waiver.rule and waiver.contains in f]
        if not matched:
            detail = f" containing '{waiver.contains}'" if waiver.contains else ""
            out.append(f"waiver: no finding of rule {waiver.rule}{detail} exists; remove the waiver")
        remaining = [f for f in remaining if f not in matched]
    return remaining + out


def main(argv: list[str] | None = None) -> int:
    folders = sys.argv[1:] if argv is None else argv
    if not folders:
        print("usage: python -m hakit_contract.lint <contract folder> [<contract folder> ...]", file=sys.stderr)
        return 2
    status = 0
    for folder in folders:
        try:
            contract = DeviceContract.load(folder)
        except ContractError as error:
            print(f"{folder}: {error}", file=sys.stderr)
            return 2
        found = lint(contract)
        for finding in found:
            print(f"{folder}: {finding}")
        if found:
            status = 1
        else:
            waived = f", {len(contract.waivers)} waived" if contract.waivers else ""
            print(f"{folder}: clean{waived}")
    return status


if __name__ == "__main__":
    sys.exit(main())
