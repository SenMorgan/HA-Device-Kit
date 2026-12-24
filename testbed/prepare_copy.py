#!/usr/bin/env python3
"""Copy a Home Assistant configuration into the testbed and point its MQTT integration at the testbed broker.

    python testbed/prepare_copy.py <unpacked backup folder> testbed/ha-config

The copy is for a migration rehearsal only. It is made safe in two independent ways:
  - this script rewrites the MQTT config entry to broker "mosquitto", port 1883, no credentials,
    no TLS, so the copy cannot log in to the production broker even if it could reach it;
  - the compose file puts Home Assistant on a network without a route to the LAN or the internet.

The source is only read. The target must be a new or empty folder inside testbed/ (it is git-ignored
there); anything else is refused. Needs only the Python standard library.
"""

from __future__ import annotations

import json
from pathlib import Path
import shutil
import sys

TESTBED = Path(__file__).resolve().parent
ENTRIES_FILE = Path(".storage") / "core.config_entries"
BROKER = "mosquitto"
PORT = 1883
# Removed from the MQTT entry: credentials and everything that belongs to another broker's transport.
DROPPED_KEYS = (
    "username", "password", "client_id", "certificate", "client_cert", "client_key", "tls_insecure",
    "transport", "ws_path", "ws_headers", "keepalive",
)
# Not copied: old logs and nested backups are large and of no use in a rehearsal.
SKIPPED = ("home-assistant.log*", "backups", "tmp_backups", "*.db-shm", "*.db-wal")


def fail(message: str) -> None:
    raise SystemExit(f"prepare_copy: {message}")


def rewrite_mqtt_entry(document: dict) -> int:
    """Point every MQTT entry at the testbed broker; return how many there were."""
    entries = document.get("data", {}).get("entries") if isinstance(document, dict) else None
    if not isinstance(entries, list):
        return 0
    count = 0
    for entry in entries:
        if isinstance(entry, dict) and entry.get("domain") == "mqtt":
            data = dict(entry.get("data") or {})
            for key in DROPPED_KEYS:
                data.pop(key, None)
            data["broker"] = BROKER
            data["port"] = PORT
            # Keep the key order stable: broker and port first, as Home Assistant writes them.
            entry["data"] = {"broker": BROKER, "port": PORT,
                             **{k: v for k, v in data.items() if k not in ("broker", "port")}}
            count += 1
    return count


def prepare(source: Path | str, target: Path | str, testbed_root: Path | str | None = None) -> None:
    source = Path(source).resolve()
    target = Path(target).resolve()
    root = (Path(testbed_root) if testbed_root is not None else TESTBED).resolve()

    if target == root or root not in target.parents:
        fail(f"the target must be a folder inside {root}; '{target}' is not")
    if not source.is_dir():
        fail(f"the source '{source}' does not exist")
    if source == target or target in source.parents or source in target.parents:
        fail("source and target must not contain each other")
    if target.exists() and (not target.is_dir() or any(target.iterdir())):
        fail(f"the target '{target}' is not empty")

    # Check before copying anything: a copy without an MQTT entry would start with whatever it has.
    entries_path = source / ENTRIES_FILE
    if not entries_path.is_file():
        fail(f"no MQTT entry: '{entries_path}' does not exist")
    try:
        document = json.loads(entries_path.read_text(encoding="utf-8"))
    except json.JSONDecodeError as error:
        fail(f"'{entries_path}' is not valid JSON: {error}")
    count = rewrite_mqtt_entry(document)
    if count == 0:
        fail(f"no MQTT entry in '{entries_path}'")

    created = not target.exists()
    try:
        shutil.copytree(source, target, dirs_exist_ok=True, ignore=shutil.ignore_patterns(*SKIPPED))
        (target / ENTRIES_FILE).write_text(json.dumps(document, indent=2, ensure_ascii=False), encoding="utf-8")
    except BaseException:
        if created:
            shutil.rmtree(target, ignore_errors=True)
        raise
    print(f"prepare_copy: {target} is ready; {count} MQTT entr{'y' if count == 1 else 'ies'} now use {BROKER}:{PORT}")


def main(argv: list[str]) -> int:
    if len(argv) != 2:
        print(__doc__, file=sys.stderr)
        return 2
    prepare(argv[0], argv[1])
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
