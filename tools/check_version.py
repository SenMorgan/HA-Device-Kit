#!/usr/bin/env python3
"""Check that a release tag equals the version written in the sources.

    python tools/check_version.py --tag v1.0.0 --kit
        the kit: library.json, HAKIT_VERSION in src/hakit/version.h, contract/pyproject.toml
    python tools/check_version.py --tag v2.0.0 --define HAKIT_FW_VERSION --file lib/defs/def.h
        a project: one #define with a string

--root is the repository (default: the current directory). The tag may be given as GitHub
passes it (refs/tags/v1.0.0). Exit code 0: all equal. 1: a difference, each one printed.
"""

from __future__ import annotations

import argparse
import json
from pathlib import Path
import re
import sys


def read_define(path: Path, name: str) -> str | None:
    if not path.is_file():
        return None
    match = re.search(rf'^\s*#\s*define\s+{re.escape(name)}\s+"([^"]*)"', path.read_text(encoding="utf-8"), re.MULTILINE)
    return match.group(1) if match else None


def read_pyproject_version(path: Path) -> str | None:
    if not path.is_file():
        return None
    in_project = False
    for line in path.read_text(encoding="utf-8").splitlines():
        if line.strip().startswith("["):
            in_project = line.strip() == "[project]"
        elif in_project:
            match = re.match(r'\s*version\s*=\s*"([^"]*)"', line)
            if match:
                return match.group(1)
    return None


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Compare a tag vX.Y.Z with the version in the sources")
    parser.add_argument("--tag", required=True)
    parser.add_argument("--root", type=Path, default=Path("."))
    parser.add_argument("--kit", action="store_true")
    parser.add_argument("--define")
    parser.add_argument("--file")
    args = parser.parse_args(argv)
    if args.kit == bool(args.define) or bool(args.define) != bool(args.file):
        parser.error("give either --kit, or --define NAME with --file PATH")

    tag = args.tag.removeprefix("refs/tags/")
    match = re.fullmatch(r"v(\d+\.\d+\.\d+)", tag)
    if not match:
        print(f"check_version: '{tag}' is not a tag of the form vX.Y.Z")
        return 1
    wanted = match.group(1)

    found: dict[str, str | None] = {}
    if args.kit:
        library = args.root / "library.json"
        found["library.json"] = json.loads(library.read_text(encoding="utf-8")).get("version") if library.is_file() else None
        found["src/hakit/version.h (HAKIT_VERSION)"] = read_define(args.root / "src" / "hakit" / "version.h", "HAKIT_VERSION")
        found["contract/pyproject.toml"] = read_pyproject_version(args.root / "contract" / "pyproject.toml")
    else:
        found[f"{args.file} ({args.define})"] = read_define(args.root / args.file, args.define)

    status = 0
    for where, version in found.items():
        if version != wanted:
            print(f"check_version: tag {tag} wants {wanted}, but {where} says {version if version else 'nothing'}")
            status = 1
    if status == 0:
        print(f"check_version: {tag} matches {', '.join(found)}")
    return status


if __name__ == "__main__":
    sys.exit(main())
