"""Play a device on the broker of the isolated testbed, in place of flashing real hardware.

    python -m hakit_contract.replay <contract folder> --host mosquitto           announce and report
    python -m hakit_contract.replay <contract folder> --host mosquitto --remove  empty retained discovery
    python -m hakit_contract.replay --messages old_device.yaml --host mosquitto  any list of messages

A contract folder is played the way the firmware behaves: the discovery payload retained, a
pause, "online" for class M, every control state retained, then the first state sample of each
topic. A messages file is for a device that does not follow the kit yet (the old firmware in a
migration rehearsal); it holds a list of {topic, payload, retain} entries, sent in order:

    messages:
      - {topic: homeassistant/sensor/old_id/config, payload: '{"name":"..."}', retain: true}
      - {topic: old/root/temperature, payload: "21.5"}

Only the testbed broker is accepted as the host: this tool must never reach a production broker.
"""

from __future__ import annotations

import argparse
from pathlib import Path
import sys
import time
from typing import Any, NamedTuple

import yaml

from .contract import ContractError, DeviceContract

ALLOWED_HOSTS = ("mosquitto", "localhost", "127.0.0.1")
DEFAULT_SETTLE_S = 2.0


class Step(NamedTuple):
    topic: str
    payload: str
    retain: bool
    pause_after: float = 0.0


def check_host(host: str) -> None:
    if host not in ALLOWED_HOSTS:
        raise SystemExit(
            f"refusing to connect to '{host}': only the testbed broker ({', '.join(ALLOWED_HOSTS)}) is allowed"
        )


def announce_steps(contract: DeviceContract, settle: float = DEFAULT_SETTLE_S) -> list[Step]:
    """What a device of this contract publishes after it connected."""
    steps = [Step(contract.discovery_topic, contract.payload, True, settle)]
    if contract.device_class == "M":
        steps.append(Step(contract.availability_topic, "online", True))
    for entry in contract.expected["controls"].values():
        last: dict[str, str] = {}
        for state in entry.get("states") or []:
            last[state.get("topic") or f"{contract.slug}/{entry['key']}/state"] = str(state["payload"])
        steps += [Step(topic, payload, True) for topic, payload in last.items()]
    seen: set[str] = set()
    for sample in contract.samples():
        if sample["topic"] not in seen:
            seen.add(sample["topic"])
            steps.append(Step(sample["topic"], sample["payload"], False))
    return steps


def remove_steps(contract: DeviceContract) -> list[Step]:
    """What removes the device from Home Assistant and leaves nothing retained on the broker."""
    steps = [Step(contract.discovery_topic, "", True)]
    if contract.device_class == "M":
        steps.append(Step(contract.availability_topic, "", True))
    topics: list[str] = []
    for entry in contract.expected["controls"].values():
        for state in entry.get("states") or []:
            topic = state.get("topic") or f"{contract.slug}/{entry['key']}/state"
            if topic not in topics:
                topics.append(topic)
    return steps + [Step(topic, "", True) for topic in topics]


def message_steps(path: Path) -> list[Step]:
    document = yaml.safe_load(path.read_text(encoding="utf-8"))
    entries = document.get("messages") if isinstance(document, dict) else None
    if not isinstance(entries, list) or not entries:
        raise SystemExit(f"{path} must hold a non-empty list under 'messages'")
    steps = []
    for entry in entries:
        if not isinstance(entry, dict) or not isinstance(entry.get("topic"), str):
            raise SystemExit(f"{path}: every message needs a 'topic'")
        payload = entry.get("payload", "")
        steps.append(Step(entry["topic"], "" if payload is None else str(payload), bool(entry.get("retain", False)),
                          float(entry.get("pause_after", 0))))
    return steps


def publish_steps(steps: list[Step], host: str, port: int, client_id: str) -> None:
    check_host(host)
    import paho.mqtt.client as mqtt  # noqa: PLC0415  (a dependency of Home Assistant)

    client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=client_id)
    client.connect(host, port, keepalive=30)
    client.loop_start()
    try:
        for step in steps:
            info = client.publish(step.topic, step.payload, qos=1, retain=step.retain)
            info.wait_for_publish(timeout=10)
            if not info.is_published():
                raise SystemExit(f"the broker did not confirm {step.topic}")
            shown = step.payload if len(step.payload) <= 60 else step.payload[:57] + "..."
            print(f"{'retained ' if step.retain else '         '}{step.topic}  {shown!r}")
            if step.pause_after:
                time.sleep(step.pause_after)
    finally:
        client.disconnect()
        client.loop_stop()


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(prog="python -m hakit_contract.replay", description=__doc__.split("\n", 1)[0])
    parser.add_argument("folder", nargs="?", type=Path, help="contract folder (discovery.json, expected.yaml)")
    parser.add_argument("--messages", type=Path, help="YAML file with a list of messages to send instead")
    parser.add_argument("--host", required=True)
    parser.add_argument("--port", type=int, default=1883)
    parser.add_argument("--remove", action="store_true", help="remove the device instead of announcing it")
    parser.add_argument("--settle", type=float, default=DEFAULT_SETTLE_S,
                        help="seconds between the discovery and the first state (default %(default)s)")
    args = parser.parse_args(argv)

    check_host(args.host)
    if (args.folder is None) == (args.messages is None):
        parser.error("give either a contract folder or --messages")
    if args.messages is not None:
        steps: list[Step] = message_steps(args.messages)
        client_id = "hakit-replay"
    else:
        try:
            contract = DeviceContract.load(args.folder)
        except ContractError as error:
            print(error, file=sys.stderr)
            return 2
        steps = remove_steps(contract) if args.remove else announce_steps(contract, args.settle)
        client_id = f"hakit-replay-{contract.slug}"
    publish_steps(steps, args.host, args.port, client_id)
    return 0


if __name__ == "__main__":
    sys.exit(main())
