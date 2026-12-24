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
    .env, anything under .vscode/;
  - a literal value for a setting whose name contains PASSWORD or SSID, written as a build flag
    (-DNAME=value), as a #define with a string, or as "name = value" / "name: value" in an .ini,
    .example or YAML file;
  - a literal value after --auth.
Accepted as "no value": nothing, "***", a ${section.option} interpolation, a YAML !secret.
"""

from __future__ import annotations

from pathlib import Path
import re
import subprocess
import sys

FORBIDDEN_NAMES = ("platformio_override.ini", "secrets.h", "credentials.h", ".env")
FORBIDDEN_FOLDERS = (".vscode",)
CONFIG_SUFFIXES = (".ini", ".example", ".yaml", ".yml", ".cfg", ".conf", ".env")

_NAME = r"[A-Za-z0-9_]*(?:PASSWORD|SSID)[A-Za-z0-9_]*"
_BUILD_FLAG = re.compile(rf"-D\s*({_NAME})=(\S*)", re.IGNORECASE)
_DEFINE = re.compile(rf"^\s*#\s*define\s+({_NAME})\s+(\".*)$", re.IGNORECASE)
_OPTION = re.compile(rf"^\s*(?:-\s+)?({_NAME})\s*[=:]\s*(.*)$", re.IGNORECASE)
_AUTH = re.compile(r"--auth(?:=|\s+|$)(\S*)")
_INTERPOLATION = re.compile(r"\$\{[^{}]+\}")


def is_placeholder(value: str) -> bool:
    """True for an empty value, ***, an interpolation or a YAML !secret reference."""
    value = value.strip()
    if value.startswith("!secret"):
        return True
    value = _INTERPOLATION.sub("", value)
    value = re.sub(r"[\"'\\\s]", "", value)
    if value[:1] in ("#", ";"):                        # only a comment follows
        return True
    return value.strip("().,;`") in ("", "***")        # also "-DNAME=" quoted in a sentence of documentation


def scan_text(name: str, text: str) -> list[tuple[int, str]]:
    """(line number, setting name) of every literal credential in one file."""
    found: list[tuple[int, str]] = []
    config = name.lower().endswith(CONFIG_SUFFIXES)
    lines = text.splitlines()
    for number, line in enumerate(lines, start=1):
        hits: list[tuple[str, str]] = [(m.group(1), m.group(2)) for m in _BUILD_FLAG.finditer(line)]
        define = _DEFINE.match(line)
        if define:
            hits.append((define.group(1), define.group(2)))
        for auth in _AUTH.finditer(line):
            value = auth.group(1)
            if not value and auth.end() == len(line.rstrip()) and number < len(lines):
                value = lines[number].strip()          # "--auth" and its value on two lines of upload_flags
            hits.append(("--auth", value))
        if config and not hits:
            option = _OPTION.match(line)
            if option and not line.lstrip().startswith(("#", ";")):
                hits.append((option.group(1), option.group(2)))
        for setting, value in hits:
            if not is_placeholder(value):
                found.append((number, setting))
    return found


def tracked_files(root: Path) -> list[str]:
    result = subprocess.run(["git", "-C", str(root), "ls-files", "-z"], capture_output=True, check=False)
    if result.returncode != 0:
        raise RuntimeError(result.stderr.decode(errors="replace").strip() or "git ls-files failed")
    return [name for name in result.stdout.decode("utf-8", errors="replace").split("\0") if name]


def check(root: Path) -> list[str]:
    findings: list[str] = []
    for name in tracked_files(root):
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
        for line, setting in scan_text(name, data.decode("utf-8", errors="replace")):
            findings.append(f"{name}:{line}: a literal value for {setting}")
    return findings


def main(argv: list[str]) -> int:
    root = Path(argv[0] if argv else ".").resolve()
    try:
        findings = check(root)
    except (RuntimeError, FileNotFoundError) as error:
        print(f"check_secrets: {root} is not a usable git repository: {error}", file=sys.stderr)
        return 2
    for finding in findings:
        print(finding)
    if findings:
        print(f"check_secrets: {len(findings)} finding(s). Real values belong in the git-ignored platformio_override.ini.")
        return 1
    print("check_secrets: clean")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
