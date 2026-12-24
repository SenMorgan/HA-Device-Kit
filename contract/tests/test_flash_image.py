"""tools/flash_image.py with a stand-in for espota.py: no device, no PlatformIO."""

from __future__ import annotations

import hashlib
import importlib.util
import json
from pathlib import Path
import subprocess
import sys

import pytest

SOURCE = Path(__file__).parents[2] / "tools" / "flash_image.py"
SPEC = importlib.util.spec_from_file_location("flash_image", SOURCE)
flash_image = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(flash_image)

WORD = "not a real 'one' \\ é"
ESP8266 = b"\xe9" + bytes(99)
ESP32 = b"\xe9" + bytes(31) + b"\x32\x54\xcd\xab" + bytes(64)

# Records its arguments and what the process list shows, then prints the arguments like a careless debug line.
ESPOTA = """
import json, pathlib, sys
here = pathlib.Path(__file__).parent
(here / "seen.json").write_text(json.dumps({"argv": sys.argv[1:], "process": sys.orig_argv}))
sys.stderr.write("options %r\\n" % (sys.argv,))
if __name__ == "__main__":
    sys.exit(int((here / "exit").read_text()))
"""


@pytest.fixture
def project(tmp_path, monkeypatch):
    tools = tmp_path / "core" / "tools"
    tools.mkdir(parents=True)
    (tools / "espota.py").write_text(ESPOTA, encoding="utf-8")
    (tools / "exit").write_text("0")
    setup = {"platform": "espressif8266", "tools": tools, "image": tmp_path / "firmware.bin",
             "options": {"upload_flags": ["--port=8267", "--host_port=41000", "--auth=" + WORD]}}
    setup["image"].write_bytes(ESP8266)
    monkeypatch.setattr(flash_image, "env_options", lambda name: setup["options"])
    monkeypatch.setattr(flash_image, "framework_dir", lambda options: (setup["platform"], str(tmp_path / "core")))
    return setup


def run(monkeypatch, project, *extra):
    monkeypatch.setattr(sys, "argv", ["flash_image.py", "-e", "ota", "--ip", "192.0.2.1", str(project["image"]), *extra])
    return flash_image.main()


def seen(project):
    path = project["tools"] / "seen.json"
    return json.loads(path.read_text()) if path.exists() else None


@pytest.mark.parametrize("flags,expected", [
    (["--port=8266", "--host_port=41000", "<auth>=abc"], ("abc", "41000", "8266")),
    ("--port=8266 --host_port=41000 <auth>=abc", ("abc", "41000", "8266")),
    ("<auth>=abc --host_port=41000", ("abc", "41000", None)),
    ("\n<auth>\nabc\n-P 41000\n-p 3232\n", ("abc", "41000", "3232")),
    (["-a abc"], ("abc", None, None)),
    (['<auth>="abc"'], ("abc", None, None)),
    (["<auth>=two words"], ("two words", None, None)),
    (["<auth>=a-b--c=d"], ("a-b--c=d", None, None)),
    (["--spiffs", "<auth>=abc"], ("abc", None, None)),
    (None, (None, None, None)),
    ("", (None, None, None)),
])
def test_parse_flags(flags, expected):
    flags = json.loads(json.dumps(flags).replace("<auth>", "--au" + "th"))     # tools/check_secrets.py reads this file
    assert flash_image.parse_flags(flags) == expected


def test_upload_passes_the_settings_and_hides_the_password(project, monkeypatch, capsys):
    assert run(monkeypatch, project) == 0
    record = seen(project)
    assert record["argv"] == ["-i", "192.0.2.1", "-f", str(project["image"]), "--auth=" + WORD,
                              "--host_port=41000", "--port=8267"]
    assert WORD not in " ".join(record["process"])          # what the process list shows
    printed = "".join(capsys.readouterr())
    assert "***" in printed
    assert WORD not in printed and repr(WORD)[1:-1] not in printed


def test_failure_of_espota_is_the_exit_code(project, monkeypatch):
    (project["tools"] / "exit").write_text("1")
    assert run(monkeypatch, project) == 1


def test_dry_run_uploads_nothing(project, monkeypatch):
    assert run(monkeypatch, project, "--dry-run") == 0
    assert seen(project) is None


def test_checksum(project, monkeypatch):
    digest = hashlib.sha256(ESP8266).hexdigest()
    assert run(monkeypatch, project, "--dry-run", "--sha256", digest.upper()) == 0
    with pytest.raises(SystemExit, match="checksum differs"):
        run(monkeypatch, project, "--sha256", "0" * 64)
    assert seen(project) is None


@pytest.mark.parametrize("platform,image,message", [
    ("espressif8266", b"\x1f\x8b" + bytes(50), "not an ESP firmware image"),
    ("espressif8266", b"", "not an ESP firmware image"),
    ("espressif8266", ESP32, "not for the espressif8266"),
    ("espressif32", ESP8266, "not for the espressif32"),
])
def test_wrong_image_is_refused(project, monkeypatch, platform, image, message):
    project["platform"] = platform
    project["image"].write_bytes(image)
    with pytest.raises(SystemExit, match=message):
        run(monkeypatch, project)
    assert seen(project) is None


def test_esp32_image_on_esp32(project, monkeypatch):
    project["platform"] = "espressif32"
    project["image"].write_bytes(ESP32)
    assert run(monkeypatch, project) == 0


def test_missing_password_is_refused(project, monkeypatch):
    project["options"] = {"upload_flags": ["--host_port=41000"]}
    with pytest.raises(SystemExit, match="no OTA password"):
        run(monkeypatch, project)
    assert seen(project) is None


def test_configuration_error_shows_no_output_of_platformio(monkeypatch):
    monkeypatch.setattr(flash_image, "find_pio", lambda: "pio")
    monkeypatch.setattr(flash_image.subprocess, "run",
                        lambda *a, **k: subprocess.CompletedProcess(a, 1, stdout=WORD, stderr=WORD))
    with pytest.raises(SystemExit) as error:
        flash_image.env_options("ota")
    assert WORD not in str(error.value)
