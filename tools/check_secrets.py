#!/usr/bin/env python3
"""Fail if a tracked file holds a credential or a network name (rule 10.1).

    python tools/check_secrets.py [repository root]

Exit code 0: clean. 1: findings, printed as file:line and the name of the setting, never its
value. 2: not a git repository.

Only files that git tracks are read, so the git-ignored platformio_override.ini and the
.vscode/ folder PlatformIO generates (it copies every build flag, passwords included, into
c_cpp_properties.json) are never opened.

Findings:
  - a tracked file that must not be tracked: platformio_override.ini, secrets.h, credentials.h,
    .env, c_cpp_properties.json, anything under .vscode/;
  - a literal value for a setting whose name contains PASSWORD, SSID or TOKEN, or PASS as a word
    of its own (MQTT_PASS), written as a build flag (-DNAME=value), as a #define with a string, as
    "name = value" / "name: value" in an .ini, .example or YAML file, or as name = "value" in a
    C or C++ source file;
  - a literal value after --auth= anywhere, and after "--auth <value>" (also on the next line)
    in an .ini, .example or YAML file.
Accepted as "no value": nothing, exactly "***", an interpolation (${section.option}, ${{ expr }},
or a {name} field of a format string in source code), a YAML !secret.

Commented-out lines count too. In a comment of a configuration file "name = value" is read only
when the value is one word or one quoted string, and "--auth value" only when the comment starts
with it: the rest is prose.

A value that is meant to be public (the default of a setup access point, say) is waived by a line in
the tracked file .check-secrets-allow of the repository root:

    include/secrets.h.example AP_PASSWORD 0123456789ab  # public default of the setup portal

One file, one setting, the digest of the value (the first 12 hex digits of its SHA-256; an entry
without one is a finding that prints it) and a reason: another value of the same setting is a
finding again. It cannot waive a file that must not be tracked, --auth, or a setting for MQTT, OTA,
WIFI, a broker or Home Assistant (HA_). Waived findings are printed; an entry that waives nothing is
a finding.

This is a net, not a proof. It does not see a setting with another name (WIFI_KEY, API_SECRET), a value
reached through a second macro, or a value put together at run time; and whoever commits a value can
commit its waiver, so a change of the waiver file deserves a look in every review.
"""

from __future__ import annotations

import hashlib
from pathlib import Path
import re
import subprocess
import sys

FORBIDDEN_NAMES = ("platformio_override.ini", "secrets.h", "credentials.h", ".env", "c_cpp_properties.json")
FORBIDDEN_FOLDERS = (".vscode",)
CONFIG_SUFFIXES = (".ini", ".example", ".yaml", ".yml", ".cfg", ".conf", ".env")
SOURCE_SUFFIXES = (".h", ".hpp", ".c", ".cc", ".cpp", ".ino")

ALLOW_FILE = ".check-secrets-allow"
_NEVER_WAIVED = re.compile(r"(?i:--auth|MQTT|WIFI|BROKER|(?<![A-Za-z])(?:OTA|HA_))|[a-z]Ota(?![a-z])")
_ALLOW_LINE = re.compile(r"^(\S.*?)\s+([A-Za-z0-9_-]*[A-Za-z_-][A-Za-z0-9_-]*?)(?:\s+([0-9a-f]{12}))?\s+#\s*(\S.*)$")

_NAME = r"[A-Za-z0-9_]*(?:PASSWORD|SSID|TOKEN|(?<![A-Za-z])PASS(?![A-Za-z]))[A-Za-z0-9_]*"
_BUILD_FLAG = re.compile(rf"-D\s*({_NAME})=(\S*)", re.IGNORECASE)
_DEFINE = re.compile(rf"^\s*(?://\s*)?#\s*define\s+({_NAME})\s+((?:\(\s*)*\".*)$", re.IGNORECASE)
_DEFINE_CONTINUED = re.compile(rf"^\s*(?://\s*)?#\s*define\s+{_NAME}[\s(]*\\\s*$", re.IGNORECASE)
_OPTION = re.compile(rf"^\s*(?:-\s+)?({_NAME})\s*[=:]\s*(.*)$", re.IGNORECASE)
_STRING = r"\"(?:[^\"\\]|\\.)*\""
_ASSIGNMENT = re.compile(rf"\b({_NAME})\s*(?:\[[^\]]*\])?\s*(?:=[\s({{]*|\{{\s*)({_STRING}(?:\s*{_STRING})*)", re.IGNORECASE)
_COMMENT_MARK = re.compile(r"^\s*[#;]+\s*")
_ONE_VALUE = re.compile(r"\"[^\"]*\"|'[^']*'|\S*")
_AUTH_EQUALS = re.compile(r"--auth[=](\S*)")
_AUTH_SPACED = re.compile(r"--auth(?:\s+|$)(\S*)")      # configuration files only: prose says "--auth for ..."
_INTERPOLATION = re.compile(r"\$?\{[^{}]+\}")


def is_placeholder(value: str) -> bool:
    """True for an empty value, exactly ***, an interpolation or a YAML !secret reference."""
    value = value.strip()
    if value.startswith("!secret"):
        return True
    value = re.sub(r"\s+[#;][^\"']*$", "", value)           # a trailing comment
    value = re.sub(r"\$\{\{[^{}]*\}\}", "", value)          # a GitHub Actions expression
    value = _INTERPOLATION.sub("", value)
    value = re.sub(r"\\[nrt]", "", value)               # an escape sequence at the end of a string in source code
    value = re.sub(r"[\"'\\\s]", "", value)
    if value[:1] in ("#", ";"):                        # only a comment follows
        return True
    # "-DNAME=" quoted in a sentence, the end of a code line, the placeholder itself
    return value.strip("().,;:`[]") in ("", "***")


def digest(value: str) -> str:
    """What binds a waiver to a value: of the text between the outer quotes, without a trailing comment."""
    value = re.sub(r"\s+(?://|/\*|[#;])[^\"']*$", "", value.strip())
    value = value.strip("(){}; \t")
    if value[:1] in ("\"", "'", "\\"):
        value = value.strip("\\\"'")
    return hashlib.sha256(value.encode("utf-8")).hexdigest()[:12]


def scan_text(name: str, text: str) -> list[tuple[int, str, str]]:
    """(line number, setting name, digest of the value) of every literal credential in one file."""
    found: list[tuple[int, str, str]] = []
    config = name.lower().endswith(CONFIG_SUFFIXES)
    source = name.lower().endswith(SOURCE_SUFFIXES)
    lines = text.splitlines()
    for number, line in enumerate(lines, start=1):
        if _DEFINE_CONTINUED.match(line) and number < len(lines):
            line = line.rstrip()[:-1] + lines[number].lstrip()
        commented = config and line.lstrip().startswith(("#", ";"))
        if commented and not _DEFINE.match(line):
            line = _COMMENT_MARK.sub("", line)
        hits: list[tuple[str, str]] = [(m.group(1), m.group(2)) for m in _BUILD_FLAG.finditer(line)]
        define = _DEFINE.match(line)
        if define:
            hits.append((define.group(1), define.group(2)))
        if source:
            hits.extend((m.group(1), m.group(2)) for m in _ASSIGNMENT.finditer(line))
        hits.extend(("--auth", auth.group(1)) for auth in _AUTH_EQUALS.finditer(line))
        for auth in _AUTH_SPACED.finditer(line) if config and (not commented or line.startswith("--auth")) else ():
            value = auth.group(1)
            if not value and auth.end() == len(line.rstrip()) and number < len(lines):
                value = lines[number].strip()          # "--auth" and its value on two lines of upload_flags
            hits.append(("--auth", value))
        if config and not hits:
            option = _OPTION.match(line)
            if option and (not commented or _ONE_VALUE.fullmatch(option.group(2).strip())):
                hits.append((option.group(1), option.group(2)))
        for setting, value in hits:
            if not is_placeholder(value):
                found.append((number, setting, digest(value)))
    return found


def tracked_files(root: Path) -> list[str]:
    result = subprocess.run(["git", "-C", str(root), "ls-files", "-z"], capture_output=True, check=False)
    if result.returncode != 0:
        raise RuntimeError(result.stderr.decode(errors="replace").strip() or "git ls-files failed")
    return [name for name in result.stdout.decode("utf-8", errors="replace").split("\0") if name]


def read_waivers(root: Path, names: list[str]) -> tuple[dict[tuple[str, str, str], str], list[str]]:
    """({(file, setting, digest or ""): reason}, findings about the waiver file itself)."""
    waivers: dict[tuple[str, str, str], str] = {}
    findings: list[str] = []
    if ALLOW_FILE not in names:
        return waivers, findings
    for number, line in enumerate((root / ALLOW_FILE).read_text(encoding="utf-8").splitlines(), start=1):
        if not line.strip() or line.startswith("#"):
            continue
        entry = _ALLOW_LINE.match(line)
        if not entry:
            findings.append(f"{ALLOW_FILE}:{number}: expected 'file SETTING digest  # reason'")
        elif _NEVER_WAIVED.search(entry.group(2)):
            findings.append(f"{ALLOW_FILE}:{number}: {entry.group(2)} cannot be waived")
        else:
            waivers[(entry.group(1), entry.group(2), entry.group(3) or "")] = entry.group(4).strip()
    return waivers, findings


def check(root: Path, waived: list[str] | None = None) -> list[str]:
    names = tracked_files(root)
    waivers, findings = read_waivers(root, names)
    used: set[tuple[str, str, str]] = set()
    for name in names:
        parts = Path(name).parts
        if parts[-1] in FORBIDDEN_NAMES or any(folder in parts[:-1] for folder in FORBIDDEN_FOLDERS):
            findings.append(f"{name}: this file must not be tracked")
            continue
        path = root / name
        try:
            data = path.read_bytes()
        except OSError:
            continue
        if b"\0" in data[:8192]:
            continue
        for line, setting, value_digest in scan_text(name, data.decode("utf-8", errors="replace")):
            entry = (name, setting, value_digest)
            if entry in waivers:
                used.add(entry)
                if waived is not None:
                    waived.append(f"{name}:{line}: {setting} waived: {waivers[entry]}")
                continue
            hint = ""
            if (name, setting, "") in waivers:
                used.add((name, setting, ""))
                hint = f" (its entry in {ALLOW_FILE} lacks the digest of the public value: {value_digest})"
            findings.append(f"{name}:{line}: a literal value for {setting}{hint}")
    for name, setting, value_digest in waivers:
        if (name, setting, value_digest) not in used:
            findings.append(f"{ALLOW_FILE}: the entry for {setting} in {name} waives nothing, remove it")
    return findings


def main(argv: list[str]) -> int:
    root = Path(argv[0] if argv else ".").resolve()
    waived: list[str] = []
    try:
        findings = check(root, waived)
    except (RuntimeError, FileNotFoundError) as error:
        print(f"check_secrets: {root} is not a usable git repository: {error}", file=sys.stderr)
        return 2
    for line in waived + findings:
        print(line)
    if findings:
        print(f"check_secrets: {len(findings)} finding(s). Real values belong in the git-ignored platformio_override.ini.")
        return 1
    print("check_secrets: clean")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
