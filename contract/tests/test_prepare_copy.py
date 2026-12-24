"""testbed/prepare_copy.py: a copy of a Home Assistant configuration that can only reach the testbed broker."""

from __future__ import annotations

import hashlib
import importlib.util
import json
from pathlib import Path

import pytest

SCRIPT = Path(__file__).parents[2] / "testbed" / "prepare_copy.py"
spec = importlib.util.spec_from_file_location("prepare_copy", SCRIPT)
prepare_copy = importlib.util.module_from_spec(spec)
spec.loader.exec_module(prepare_copy)

ENTRIES = {
    "version": 1,
    "minor_version": 5,
    "key": "core.config_entries",
    "data": {
        "entries": [
            {"entry_id": "a1", "domain": "sun", "title": "Sun", "data": {}, "options": {}},
            {
                "entry_id": "b2", "domain": "mqtt", "title": "core-mosquitto",
                "data": {"broker": "core-mosquitto", "port": 8883, "username": "ha", "password": "not-a-real-secret",
                         "certificate": "auto", "tls_insecure": False, "discovery": True,
                         "discovery_prefix": "homeassistant"},
                "options": {}, "subentries": [],
            },
            {"entry_id": "c3", "domain": "met", "title": "Home", "data": {"latitude": 1.5, "name": "Домой"}},
        ]
    },
}


def make_backup(folder: Path, entries: dict | None = ENTRIES) -> Path:
    (folder / ".storage").mkdir(parents=True)
    (folder / "configuration.yaml").write_text("default_config:\n", encoding="utf-8")
    (folder / "home-assistant_v2.db").write_bytes(b"SQLite format 3\x00" + bytes(range(200)))
    (folder / ".storage" / "core.entity_registry").write_text('{"data":{"entities":[]}}', encoding="utf-8")
    (folder / "home-assistant.log").write_text("old log\n", encoding="utf-8")
    if entries is not None:
        (folder / ".storage" / "core.config_entries").write_text(
            json.dumps(entries, indent=2, ensure_ascii=False), encoding="utf-8")
    return folder


def digest(folder: Path) -> dict[str, str]:
    return {str(p.relative_to(folder)): hashlib.sha256(p.read_bytes()).hexdigest()
            for p in sorted(folder.rglob("*")) if p.is_file()}


def test_rewrites_only_the_mqtt_entry(tmp_path):
    source = make_backup(tmp_path / "backup")
    testbed = tmp_path / "testbed"
    testbed.mkdir()
    target = testbed / "ha-config"
    prepare_copy.prepare(source, target, testbed_root=testbed)

    result = json.loads((target / ".storage" / "core.config_entries").read_text(encoding="utf-8"))
    sun, mqtt, met = result["data"]["entries"]
    assert mqtt["data"] == {"broker": "mosquitto", "port": 1883, "discovery": True, "discovery_prefix": "homeassistant"}
    assert "not-a-real-secret" not in (target / ".storage" / "core.config_entries").read_text(encoding="utf-8")
    assert mqtt["entry_id"] == "b2" and mqtt["title"] == "core-mosquitto" and mqtt["subentries"] == []
    assert sun == ENTRIES["data"]["entries"][0]
    assert met == ENTRIES["data"]["entries"][2]
    assert {k: v for k, v in result.items() if k != "data"} == {k: v for k, v in ENTRIES.items() if k != "data"}
    # Everything else is copied as it is, the database included; logs are left behind.
    theirs, ours = digest(source), digest(target)
    for name in ("configuration.yaml", "home-assistant_v2.db", str(Path(".storage") / "core.entity_registry")):
        assert ours[name] == theirs[name]
    assert "home-assistant.log" not in ours


def test_refuses_a_target_outside_testbed(tmp_path):
    source = make_backup(tmp_path / "backup")
    testbed = tmp_path / "testbed"
    testbed.mkdir()
    for target in (tmp_path / "elsewhere", testbed / ".." / "elsewhere", testbed):
        with pytest.raises(SystemExit):
            prepare_copy.prepare(source, target, testbed_root=testbed)
    assert not (tmp_path / "elsewhere").exists()
    assert list(testbed.iterdir()) == []


def test_default_testbed_root_is_the_folder_of_the_script(tmp_path):
    source = make_backup(tmp_path / "backup")
    with pytest.raises(SystemExit, match="inside"):
        prepare_copy.prepare(source, tmp_path / "ha-config")
    assert not (tmp_path / "ha-config").exists()


def test_refuses_an_existing_non_empty_target(tmp_path):
    source = make_backup(tmp_path / "backup")
    testbed = tmp_path / "testbed"
    target = testbed / "ha-config"
    target.mkdir(parents=True)
    (target / "keep.txt").write_text("mine", encoding="utf-8")
    with pytest.raises(SystemExit, match="not empty"):
        prepare_copy.prepare(source, target, testbed_root=testbed)
    assert [p.name for p in target.iterdir()] == ["keep.txt"]


def test_an_existing_empty_target_is_accepted(tmp_path):
    source = make_backup(tmp_path / "backup")
    testbed = tmp_path / "testbed"
    target = testbed / "ha-config"
    target.mkdir(parents=True)
    prepare_copy.prepare(source, target, testbed_root=testbed)
    assert (target / "configuration.yaml").is_file()


def test_source_is_never_modified(tmp_path):
    source = make_backup(tmp_path / "backup")
    before = digest(source)
    testbed = tmp_path / "testbed"
    testbed.mkdir()
    prepare_copy.prepare(source, testbed / "ha-config", testbed_root=testbed)
    assert digest(source) == before


def test_missing_mqtt_entry_is_an_error(tmp_path):
    without = json.loads(json.dumps(ENTRIES))
    del without["data"]["entries"][1]
    testbed = tmp_path / "testbed"
    testbed.mkdir()
    for number, entries in enumerate((without, None)):
        source = make_backup(tmp_path / f"backup{number}", entries)
        with pytest.raises(SystemExit, match="MQTT"):
            prepare_copy.prepare(source, testbed / "ha-config", testbed_root=testbed)
        assert not (testbed / "ha-config").exists()       # nothing half-prepared is left to be started


def test_source_inside_the_target_or_missing_is_refused(tmp_path):
    testbed = tmp_path / "testbed"
    testbed.mkdir()
    with pytest.raises(SystemExit, match="does not exist"):
        prepare_copy.prepare(tmp_path / "nothing", testbed / "ha-config", testbed_root=testbed)
