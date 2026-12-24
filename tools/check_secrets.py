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
"""

from __future__ import annotations

from pathlib import Path
import re
import subprocess
import sys

FORBIDDEN_NAMES = ("platformio_override.ini", "secrets.h", "credentials.h", ".env", "c_cpp_properties.json")
FORBIDDEN_FOLDERS = (".vscode",)
CONFIG_SUFFIXES = (".ini", ".example", ".yaml", ".yml", ".cfg", ".conf", ".env")
SOURCE_SUFFIXES = (".h", ".hpp", ".c", ".cc", ".cpp", ".ino")

_NAME = r"[A-Za-z0-9_]*(?:PASSWORD|SSID|TOKEN|(?<![A-Za-z])PASS(?![A-Za-z]))[A-Za-z0-9_]*"
_BUILD_FLAG = re.compile(rf"-D\s*({_NAME})=(\S*)", re.IGNORECASE)
_DEFINE = re.compile(rf"^\s*(?://\s*)?#\s*define\s+({_NAME})\s+(\".*)$", re.IGNORECASE)
_OPTION = re.compile(rf"^\s*(?:-\s+)?({_NAME})\s*[=:]\s*(.*)$", re.IGNORECASE)
_ASSIGNMENT = re.compile(rf"\b({_NAME})\s*(?:\[[^\]]*\])?\s*=\s*(\"(?:[^\"\\]|\\.)*\")", re.IGNORECASE)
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


def scan_text(name: str, text: str) -> list[tuple[int, str]]:
    """(line number, setting name) of every literal credential in one file."""
    found: list[tuple[int, str]] = []
    config = name.lower().endswith(CONFIG_SUFFIXES)
    source = name.lower().endswith(SOURCE_SUFFIXES)
    lines = text.splitlines()
    for number, line in enumerate(lines, start=1):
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
