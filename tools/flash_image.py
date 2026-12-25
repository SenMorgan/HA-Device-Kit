#!/usr/bin/env python3
"""Upload a prebuilt firmware image over ArduinoOTA, for example a rollback image.

`pio run -t nobuild -t upload` cannot do this: with espressif8266 4.2.1 it stops with
"Could not find LD script" before the upload. This tool runs the espota.py of the installed core
with the settings of a PlatformIO environment. It never prints the OTA password and does not put
it on a command line (the process list).

    python flash_image.py -e d1_mini-OTA --ip <DEVICE_IP> firmware.bin [--sha256 HEX] [--dry-run]

Run it in the project folder. Exit code 0: the device confirmed the image. Always pass --sha256 for
a rollback: the other checks only tell an ESP8266 image from an ESP32 one.
"""
import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys

# The first segment of an ESP32 application begins with its description (esp_app_desc_t), behind
# 24 + 8 bytes of headers. An ESP8266 image has code or data there.
ESP32_APP_MAGIC = bytes.fromhex("3254cdab")
ESP32_APP_MAGIC_AT = 32

ESPOTA_FLAGS = "--(?:ip|host_ip|port|host_port|auth|file|spiffs|debug|progress|timeout|md5-target)|-[iIpPafsdrtm]"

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
    """-> (OTA password, host port, device port) from upload_flags, None for what is missing.

    One flag per line or several on one line; the value behind "=", a space or a line break.
    """
    if not isinstance(flags, str):
        flags = "\n".join(flags or [])
    auth = host_port = device_port = None
    # Only a flag that espota.py knows begins a new one; anything else belongs to the value.
    for flag in re.split(r"\s+(?=(?:%s)(?:[=\s]|$))" % ESPOTA_FLAGS, flags.strip()):
        match = re.match(r"(--?[A-Za-z_]+)[=\s]\s*(.+)$", flag, re.DOTALL)
        if not match:
            continue
        name, value = match.group(1), match.group(2).strip().strip('"')
        if name in ("--auth", "-a"):
            auth = value
        elif name in ("--host_port", "-P"):
            host_port = value
        elif name in ("--port", "-p"):
            device_port = value
    for port in (host_port, device_port):
        if port is not None and not port.isdigit():
            sys.exit("a port in upload_flags is not a number")
    return auth, host_port, device_port


# Runs in PlatformIO's own Python. Two versions of one framework can be installed side by side, and
# platform_packages can name another one: only PlatformIO knows the folder of this environment. The
# platform's own platform.py is not loaded, so nothing is installed or changed.
PACKAGE_DIR_SCRIPT = """
import json, os, sys
from platformio.package.manager.platform import PlatformPackageManager
from platformio.platform.base import PlatformBase
request = json.load(sys.stdin)
package = PlatformPackageManager().get_package(request["platform"])
answer = {}
if package:
    platform = PlatformBase(os.path.join(package.path, "platform.json"))
    platform._custom_packages = request["platform_packages"]
    answer["name"] = platform.name
    framework = request["frameworks"].get(platform.name)
    if framework in platform.packages:
        answer["dir"] = platform.get_package_dir(framework)
print("\\n" + json.dumps(answer))
"""


def secrets_of(options):
    """Every value of the environment that may be a credential: the password and the -D values."""
    found = {parse_flags(options.get("upload_flags"))[0] or ""}
    flags = options.get("build_flags") or ""
    for value in re.findall(r"-D\s*\w+=(.*)", flags if isinstance(flags, str) else "\n".join(flags)):
        found.add(value.strip().strip("\\\"' "))
    return sorted(filter(None, found), key=len, reverse=True)


def explain(problem, run, options):
    """The problem and the end of the child's error output, without any credential."""
    text = (run.stderr or "").strip()
    for secret in secrets_of(options):
        text = mask(text, secret)
    return "%s (exit code %d)%s" % (problem, run.returncode, "\n  " + text[-600:].replace("\n", "\n  ") if text else "")


def fallback_dir(options, reason):
    """The core folder without PlatformIO's help, only where there is no choice to get wrong."""
    print(reason)
    match = re.match(r"(?:platformio/)?(espressif8266|espressif32)\s*(?:@[^/:]*)?$", str(options.get("platform") or "").strip())
    if not match or options.get("platform_packages") or os.environ.get("PLATFORMIO_PACKAGES_DIR"):
        sys.exit("cannot tell the Arduino core of this environment, nothing uploaded")
    packages = os.path.join(core_dir(), "packages")
    name = FRAMEWORKS[match.group(1)]
    found = [entry for entry in (os.listdir(packages) if os.path.isdir(packages) else [])
             if entry == name or entry.startswith(name + "@")]
    if len(found) != 1:
        sys.exit("%d versions of %s are installed, cannot tell which one belongs to this environment, nothing uploaded"
                 % (len(found), name))
    print("using the only installed core: %s" % found[0])
    return match.group(1), os.path.join(packages, found[0])


def framework_dir(options):
    """-> (platform name, folder of the Arduino core this environment builds with)."""
    info = subprocess.run([find_pio(), "system", "info", "--json-output"],
                          capture_output=True, text=True, encoding="utf-8")
    try:
        python = json.loads(info.stdout)["python_exe"]["value"]
    except (ValueError, KeyError, TypeError):
        return fallback_dir(options, explain("cannot ask PlatformIO for its Python", info, options))
    packages = options.get("platform_packages") or []
    if isinstance(packages, str):
        packages = [line.strip() for line in packages.split("\n") if line.strip()]
    request = {"platform": options.get("platform") or "", "platform_packages": packages, "frameworks": FRAMEWORKS}
    # -I: not the project folder on the module path, a json.py there would run instead of the real one.
    try:
        run = subprocess.run([python, "-I", "-X", "utf8", "-c", PACKAGE_DIR_SCRIPT], input=json.dumps(request),
                             capture_output=True, text=True, encoding="utf-8")
    except OSError as error:
        return fallback_dir(options, "cannot start PlatformIO's Python: %s" % type(error).__name__)
    try:
        if run.returncode != 0:
            raise ValueError
        answer = json.loads(run.stdout.strip().split("\n")[-1])
    except ValueError:
        return fallback_dir(options, explain("cannot ask PlatformIO for the framework of this environment", run, options))
    if not answer:
        sys.exit("the platform of this environment is not installed, build the project once")
    if answer["name"] not in FRAMEWORKS:
        sys.exit("unsupported platform")
    if not answer.get("dir"):
        sys.exit("the Arduino core of this environment is not installed, build the project once")
    return answer["name"], answer["dir"]


# espota.py takes the password only as an argument. It gets one inside its own process: the
# arguments of a process are readable by other programs and end up in audit logs, standard input not.
RUN_ESPOTA = """
import json, runpy, sys
sys.argv = json.loads(sys.stdin.readline())
runpy.run_path(sys.argv[0], run_name="__main__")
"""


def run_espota(espota, arguments):
    return subprocess.run([sys.executable, "-I", "-X", "utf8", "-c", RUN_ESPOTA], input=json.dumps([espota] + arguments).encode("ascii"),
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT)


def mask(text, secret):
    """text without the secret, also where it was printed escaped."""
    for form in sorted({secret, repr(secret)[1:-1], ascii(secret)[1:-1], json.dumps(secret)[1:-1]}, key=len, reverse=True):
        text = text.replace(form, "***")
    return text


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
    platform, framework = framework_dir(options)
    if (data[ESP32_APP_MAGIC_AT:ESP32_APP_MAGIC_AT + 4] == ESP32_APP_MAGIC) != (platform == "espressif32"):
        sys.exit("the image is not for the %s of this environment, nothing uploaded" % platform)
    espota = os.path.join(framework, "tools", "espota.py")
    if not os.path.isfile(espota):
        sys.exit("espota.py not found, build the project once")
    auth, host_port, device_port = parse_flags(options.get("upload_flags"))
    print("environment %s, core %s, password set: %s, host port: %s, device port: %s"
          % (args.environment, os.path.basename(framework), bool(auth), host_port, device_port or "default"))
    if not auth:
        sys.exit("no OTA password in upload_flags of this environment")
    if args.dry_run:
        return 0

    arguments = ["-i", args.ip, "-f", args.image, "--auth=" + auth]
    if host_port:
        arguments.append("--host_port=" + host_port)
    if device_port:
        arguments.append("--port=" + device_port)
    run = run_espota(espota, arguments)
    output = mask(run.stdout.decode("utf-8", "replace"), auth)
    print(output.strip()[-600:])
    print("espota exit code %d" % run.returncode)
    return run.returncode


if __name__ == "__main__":
    sys.exit(main())
