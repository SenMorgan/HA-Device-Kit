"""Shared payloads and helpers of the experiments."""

from __future__ import annotations

import copy
import json
import logging
from pathlib import Path
from typing import Any

PAYLOADS = Path(__file__).parent / "payloads"

BASE_M: dict[str, Any] = json.loads((PAYLOADS / "base_m.json").read_text(encoding="utf-8"))
BASE_B: dict[str, Any] = json.loads((PAYLOADS / "base_b.json").read_text(encoding="utf-8"))

TOPIC = "homeassistant/device/exp_device/config"
STATE_TOPIC = "exp-device/state"
AVAILABILITY_TOPIC = "exp-device/availability"
RELAY_STATE_TOPIC = "exp-device/relay/state"

TEMP = "sensor.exp_device_temperature"
RSSI = "sensor.exp_device_rssi"
REASON = "sensor.exp_device_restart_reason"
UPTIME = "sensor.exp_device_uptime"
RELAY = "switch.exp_device_relay"

INVALID_DEVICE_LOG = "Invalid MQTT device discovery payload"


def dumps(config: dict[str, Any]) -> str:
    """Serialise the way the firmware does: compact, UTF-8 kept as it is."""
    return json.dumps(config, separators=(",", ":"), ensure_ascii=False)


def with_root(base: dict[str, Any], extra: dict[str, Any]) -> dict[str, Any]:
    config = copy.deepcopy(base)
    config.update(extra)
    return config


def with_sw(base: dict[str, Any], version: str) -> dict[str, Any]:
    config = copy.deepcopy(base)
    config["dev"]["sw"] = version
    config["o"]["sw"] = version
    return config


def with_cmp(base: dict[str, Any], key: str, changes: dict[str, Any] | None = None,
             drop: tuple[str, ...] = ()) -> dict[str, Any]:
    """Copy of base with one component updated; a missing component is created."""
    config = copy.deepcopy(base)
    component = config["cmps"].setdefault(key, {})
    component.update(changes or {})
    for name in drop:
        component.pop(name, None)
    return config


def rssi_enabled(base: dict[str, Any]) -> dict[str, Any]:
    """rssi is disabled by default (rule 8.1) and then has no state; enable it to observe one."""
    return with_cmp(base, "rssi", drop=("en",))


def sample(**overrides: Any) -> str:
    """A complete class M state document; keyword arguments replace values (None -> null)."""
    document: dict[str, Any] = {
        "rssi": -61,
        "restart_reason": "power_on",
        "uptime": 86400,
        "temperature": 22.4,
    }
    document.update(overrides)
    return json.dumps(document, separators=(",", ":"))


def sample_without(*keys: str) -> str:
    document = json.loads(sample())
    for key in keys:
        del document[key]
    return json.dumps(document, separators=(",", ":"))


SAMPLE = sample()


def problems(caplog: Any) -> list[str]:
    """Warnings and errors Home Assistant logged, without the noise of the test environment."""
    noise = ("aiohttp_fast_zlib", "asyncio")
    return [
        f"{record.levelname} {record.name}: {record.getMessage()}"
        for record in caplog.records
        if record.levelno >= logging.WARNING
        and record.name not in noise
        and "No ACK from MQTT server" not in record.getMessage()   # the mocked client never acks
    ]


def published(mqtt_client_mock: Any) -> list[tuple[Any, ...]]:
    """(topic, payload, qos, retain) of everything Home Assistant published, in order."""
    return [tuple(call.args[:4]) for call in mqtt_client_mock.publish.call_args_list]
