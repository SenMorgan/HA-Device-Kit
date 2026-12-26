#!/usr/bin/env python3
"""Prove that templates/platformio.ini picks up the override the way its header says.

    python tools/check_template.py [--pio <path to pio>] [--show]

Copies the template and the override example into a temporary folder, puts dummy values into the
override, asks PlatformIO for the resolved configuration ("pio project config") and checks it.
Nothing is built. --show prints the resolved options that matter.
"""

from __future__ import annotations

import argparse
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

TEMPLATES = Path(__file__).resolve().parent.parent / "templates"
OTA = "dummy-ota-pw"
EXTRA = "-DEXTRA_FROM_OVERRIDE=1"


def resolved(pio: str, folder: Path) -> dict[str, dict[str, object]]:
    result = subprocess.run([pio, "project", "config", "--json-output", "-d", str(folder)],
                            capture_output=True, text=True, check=False)
    if result.returncode != 0:
        raise RuntimeError((result.stdout + result.stderr).strip())
    return {section: dict(options) for section, options in json.loads(result.stdout)}


def flat(value: object) -> list[str]:
    if isinstance(value, list):
        return [str(item) for item in value]
    return str(value).split()


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n", 1)[0])
    parser.add_argument("--pio", default="pio")
    parser.add_argument("--show", action="store_true")
    args = parser.parse_args(argv)
    if shutil.which(args.pio) is None:
        print(f"check_template: PlatformIO not found as '{args.pio}'; give its path with --pio", file=sys.stderr)
        return 2

    problems: list[str] = []
    with tempfile.TemporaryDirectory() as temporary:
        folder = Path(temporary)
        shutil.copy(TEMPLATES / "platformio.ini", folder / "platformio.ini")

        # 1. Without the override nothing can be resolved: no build with missing settings.
        try:
            resolved(args.pio, folder)
            problems.append("the template resolves without platformio_override.ini")
        except RuntimeError as error:
            if args.show:
                print("without platformio_override.ini:", str(error).splitlines()[-1])

        # 2. With the example, changed to recognisable dummy values.
        example = (TEMPLATES / "platformio_override.ini.example").read_text(encoding="utf-8")
        override = example.replace("ota_password = ***", f"ota_password = {OTA}").replace(
            "    '-DMQTT_PORT=1883'", f"    '-DMQTT_PORT=1883'\n    {EXTRA}")
        if OTA not in override or EXTRA not in override:
            problems.append("the override example no longer has the lines this check edits")
        (folder / "platformio_override.ini").write_text(override, encoding="utf-8")
        config = resolved(args.pio, folder)

        firmware = flat(config["env:d1_mini"]["build_flags"])
        ota = config["env:d1_mini_ota"]
        ota_build = flat(ota["build_flags"])
        upload = flat(ota["upload_flags"])
        native = flat(config["env:native"]["build_flags"])
        if args.show:
            print("env:d1_mini      build_flags :", " ".join(firmware))
            print("env:d1_mini_ota  build_flags :", " ".join(ota_build))
            print("env:d1_mini_ota  upload_flags:", " ".join(upload))
            print("env:d1_mini_ota  upload_port :", ota.get("upload_port"))
            print("env:native       build_flags :", " ".join(native))

        for flags, name in ((firmware, "env:d1_mini"), (ota_build, "env:d1_mini_ota")):
            for tracked in ("-std=gnu++17", "-Wall", "-Wextra"):
                if tracked not in flags:
                    problems.append(f"{name}: the tracked flag {tracked} is lost")
            for added in (EXTRA, "-DMQTT_PORT=1883", '-DWIFI_SSID="***"'):
                if not any(added in flag for flag in flags):
                    problems.append(f"{name}: the override flag {added} is not added")
            if not any(f'-DOTA_PASSWORD="{OTA}"' in flag for flag in flags):
                problems.append(f"{name}: OTA_PASSWORD does not carry the override value")
        if "--host_port=41000" not in upload:
            problems.append("upload_flags has no --host_port=41000")
        if "--port=8266" not in upload:
            problems.append("upload_flags has no --port=8266")
        if f"--auth={OTA}" not in upload:
            problems.append("--auth does not carry the override value")
        if any("OTA_PASSWORD" in flag or "WIFI" in flag or "MQTT" in flag for flag in native):
            problems.append("env:native received credentials")

    for problem in problems:
        print("check_template:", problem)
    if not problems:
        print("check_template: the override adds flags, keeps the tracked ones, and feeds OTA_PASSWORD and --auth from one value")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
