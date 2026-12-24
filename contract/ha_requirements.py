"""Print the pip requirements of the Home Assistant integrations the contract tests load.

Home Assistant core does not depend on the packages of its integrations; they are
listed in each integration's manifest and installed at run time on a real system.
The test environment has to install them up front. This walks the manifests of the
installed core for the integrations given on the command line (default: mqtt and
recorder), following ``dependencies`` and ``after_dependencies``.

Usage: python ha_requirements.py [integration ...]
"""

from __future__ import annotations

import importlib.util
import json
from pathlib import Path
import sys


def components_dir() -> Path:
    spec = importlib.util.find_spec("homeassistant")
    if spec is None or not spec.submodule_search_locations:
        raise SystemExit("homeassistant is not installed")
    return Path(spec.submodule_search_locations[0]) / "components"


def requirements(integrations: list[str]) -> list[str]:
    base = components_dir()
    seen: set[str] = set()
    found: set[str] = set()
    queue = list(integrations)
    while queue:
        domain = queue.pop()
        if domain in seen:
            continue
        seen.add(domain)
        manifest = json.loads((base / domain / "manifest.json").read_text(encoding="utf-8"))
        found.update(manifest.get("requirements", []))
        queue.extend(manifest.get("dependencies", []))
        queue.extend(manifest.get("after_dependencies", []))
    return sorted(found)


if __name__ == "__main__":
    print("\n".join(requirements(sys.argv[1:] or ["mqtt", "recorder"])))
