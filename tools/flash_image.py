#!/usr/bin/env python3
"""Upload a prebuilt firmware image over ArduinoOTA, for example a rollback image.

`pio run -t nobuild -t upload` cannot do this: with espressif8266 4.2.1 it stops with
"Could not find LD script" before the upload. This tool runs the espota.py of the installed core
with the settings of a PlatformIO environment. It never prints the OTA password.

    python flash_image.py -e d1_mini-OTA --ip <DEVICE_IP> firmware.bin [--sha256 HEX] [--dry-run]

Run it in the project folder. Exit code 0: the device confirmed the image.
"""
import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys

FRAMEWORKS = {
    "espressif8266": "framework-arduinoespressif8266",
    "espressif32": "framework-arduinoespressif32",
}


def core_dir():
    return os.environ.get("PLATFORMIO_CORE_DIR") or os.path.join(os.path.expanduser("~"), ".platformio")


def find_pio():
    found = shutil.which("pio")
    if found:
        return found
    for parts in (("penv", "Scripts", "pio.exe"), ("penv", "bin", "pio")):
        path = os.path.join(core_dir(), *parts)
        if os.path.isfile(path):
            return path
    sys.exit("PlatformIO not found")


def env_options(name):
    run = subprocess.run([find_pio(), "project", "config", "--json-output"],
                         capture_output=True, text=True, encoding="utf-8")
    if run.returncode != 0:
        sys.exit("cannot read the PlatformIO configuration (run `pio project config` yourself)")
    sections = {section: dict(options) for section, options in json.loads(run.stdout)}
    if "env:" + name not in sections:
        sys.exit("no environment %s in this project" % name)
    return sections["env:" + name]


def parse_flags(flags):
    """-> (OTA password or None, host port or None) from upload_flags."""
    if isinstance(flags, str):
        flags = flags.split("\n")
    text = [part.strip() for part in flags or [] if part.strip()]
    auth = port = None
    for flag in text:
        match = re.match(r"(?:--auth|-a)[=\s]\s*(.+)$", flag)
        if match:
            auth = match.group(1).strip().strip('"')
        match = re.match(r"(?:--host_port|-P)[=\s]\s*(\d+)$", flag)
        if match:
            port = match.group(1)
    return auth, port


def main():
    parser = argparse.ArgumentParser(description="Upload a prebuilt image over ArduinoOTA")
    parser.add_argument("image")
    parser.add_argument("-e", "--environment", required=True)
    parser.add_argument("--ip", required=True)
    parser.add_argument("--sha256", help="refuse any other image")
    parser.add_argument("--dry-run", action="store_true")
    args = parser.parse_args()

    with open(args.image, "rb") as handle:
        data = handle.read()
    digest = hashlib.sha256(data).hexdigest()
    print("image: %d bytes, sha256 %s" % (len(data), digest))
    if data[:1] != b"\xe9":
        sys.exit("not an ESP firmware image")
    if args.sha256 and args.sha256.lower() != digest:
        sys.exit("the checksum differs from the expected one, nothing uploaded")

    options = env_options(args.environment)
    platform = re.split(r"[@/ ]", str(options.get("platform", "")).replace("platformio/", ""))[0]
    if platform not in FRAMEWORKS:
        sys.exit("unsupported platform")
    espota = os.path.join(core_dir(), "packages", FRAMEWORKS[platform], "tools", "espota.py")
    if not os.path.isfile(espota):
        sys.exit("espota.py not found, build the project once")
    auth, port = parse_flags(options.get("upload_flags"))
    print("environment %s, password set: %s, host port: %s" % (args.environment, bool(auth), port))
    if not auth:
        sys.exit("no OTA password in upload_flags of this environment")
    if args.dry_run:
        return 0

    command = [sys.executable, espota, "-i", args.ip, "-f", args.image, "--auth=" + auth]
    if port:
        command.append("--host_port=" + port)
    run = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    output = run.stdout.decode("utf-8", "replace").replace(auth, "***")
    print(output.strip()[-600:])
    print("espota exit code %d" % run.returncode)
    return run.returncode


if __name__ == "__main__":
    sys.exit(main())
