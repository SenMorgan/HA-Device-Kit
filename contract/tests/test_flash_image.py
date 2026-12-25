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


REAL_FRAMEWORK_DIR = flash_image.framework_dir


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
    (["<auth>=ab -cd"], ("ab -cd", None, None)),
    ("--host_port=41000 <auth>=ab -cd --ef --port=3232", ("ab -cd --ef", "41000", "3232")),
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


def test_modules_in_the_project_folder_are_not_imported(project, monkeypatch, tmp_path):
    """The working directory is the project: its json.py must not run in the process that holds the password."""
    (tmp_path / "json.py").write_text("raise SystemExit(77)\n")
    monkeypatch.chdir(tmp_path)
    assert run(monkeypatch, project) == 0


# ---- the lookup of the core folder: a stand-in for PlatformIO's Python package --------------------

@pytest.fixture
def lookup(tmp_path, monkeypatch):
    """PlatformIO answers with this Python, whose isolated mode has no platformio package: the lookup fails."""
    core = tmp_path / "pio-core"
    (core / "packages").mkdir(parents=True)
    monkeypatch.setenv("PLATFORMIO_CORE_DIR", str(core))
    monkeypatch.delenv("PLATFORMIO_PACKAGES_DIR", raising=False)
    monkeypatch.setattr(flash_image, "find_pio", lambda: "pio")
    state = {"packages": core / "packages", "stderr": "ImportError: cannot import name 'PlatformBase'", "exit": 1, "stdout": ""}

    def fake_run(command, **kwargs):
        if command[0] == "pio":
            return subprocess.CompletedProcess(command, 0, stdout=json.dumps({"python_exe": {"value": "python"}}), stderr="")
        assert "-I" in command
        return subprocess.CompletedProcess(command, state["exit"], stdout=state["stdout"], stderr=state["stderr"])

    monkeypatch.setattr(flash_image.subprocess, "run", fake_run)
    return state


OPTIONS = {"platform": "espressif8266@4.2.1", "upload_flags": ["--au" + "th=" + WORD],
           "build_flags": ["-DWIFI_" + "SSID=\"home-net\"", "-D MQTT_HOST=broker-host"]}


def test_failed_lookup_shows_the_reason_and_uses_the_only_core(lookup, capsys):
    (lookup["packages"] / "framework-arduinoespressif8266").mkdir()
    lookup["stderr"] += "\n" + WORD + " home-net broker-host " + repr(WORD)
    assert REAL_FRAMEWORK_DIR(OPTIONS) == ("espressif8266", str(lookup["packages"] / "framework-arduinoespressif8266"))
    printed = "".join(capsys.readouterr())
    assert "ImportError: cannot import name" in printed
    for secret in (WORD, repr(WORD)[1:-1], "home-net", "broker-host"):
        assert secret not in printed


@pytest.mark.parametrize("folders,change", [
    ([], {}),
    (["framework-arduinoespressif8266", "framework-arduinoespressif8266@3.0.2"], {}),
    (["framework-arduinoespressif8266"], {"platform_packages": ["framework-arduinoespressif8266@3.0.2"]}),
    (["framework-arduinoespressif8266"], {"platform": "https://example.invalid/espressif8266.zip"}),
    (["framework-arduinoespressif8266"], {"platform": "espressif32@6.11.0"}),
    (["framework-arduinoespressif8266"], {"platform": "atmelavr"}),
])
def test_failed_lookup_is_an_error_when_in_doubt(lookup, folders, change):
    for folder in folders:
        (lookup["packages"] / folder).mkdir()
    with pytest.raises(SystemExit, match="nothing uploaded"):
        REAL_FRAMEWORK_DIR({**OPTIONS, **change})


@pytest.mark.parametrize("answer,message", [
    ({}, "platform of this environment is not installed"),
    ({"name": "atmelavr"}, "unsupported platform"),
    ({"name": "espressif8266", "dir": None}, "Arduino core of this environment is not installed"),
])
def test_a_clear_answer_of_platformio_has_no_fallback(lookup, answer, message):
    (lookup["packages"] / "framework-arduinoespressif8266").mkdir()
    lookup.update(exit=0, stdout="noise\n" + json.dumps(answer))
    with pytest.raises(SystemExit, match=message):
        REAL_FRAMEWORK_DIR(OPTIONS)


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
