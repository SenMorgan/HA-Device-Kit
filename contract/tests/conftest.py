"""Helpers of the harness self-tests: copy a fixture contract, change one thing, load it."""

from __future__ import annotations

import json
from pathlib import Path
import shutil
from typing import Any, Callable

import pytest
import yaml

from hakit_contract.contract import DeviceContract

FIXTURES = Path(__file__).parent / "fixtures"


class Workbench:
    """A private copy of one fixture contract that a test may damage."""

    def __init__(self, folder: Path) -> None:
        self.folder = folder

    def discovery(self) -> dict[str, Any]:
        return json.loads((self.folder / "discovery.json").read_text(encoding="utf-8"))

    def write_discovery(self, config: dict[str, Any]) -> None:
        text = json.dumps(config, separators=(",", ":"), ensure_ascii=False)
        (self.folder / "discovery.json").write_bytes((text + "\n").encode("utf-8"))

    def expected(self) -> dict[str, Any]:
        return yaml.safe_load((self.folder / "expected.yaml").read_text(encoding="utf-8"))

    def write_expected(self, expected: dict[str, Any]) -> None:
        (self.folder / "expected.yaml").write_text(yaml.safe_dump(expected, allow_unicode=True), encoding="utf-8")

    def change_discovery(self, mutate: Callable[[dict[str, Any]], None]) -> "Workbench":
        config = self.discovery()
        mutate(config)
        self.write_discovery(config)
        return self

    def change_expected(self, mutate: Callable[[dict[str, Any]], None]) -> "Workbench":
        expected = self.expected()
        mutate(expected)
        self.write_expected(expected)
        return self

    def write_waivers(self, waivers: list[dict[str, str]]) -> "Workbench":
        (self.folder / "lint_waivers.yaml").write_text(yaml.safe_dump({"waivers": waivers}), encoding="utf-8")
        return self

    def load(self) -> DeviceContract:
        return DeviceContract.load(self.folder)


@pytest.fixture
def bench(tmp_path: Path) -> Callable[[str], Workbench]:
    count = 0

    def make(name: str) -> Workbench:
        nonlocal count
        count += 1
        target = tmp_path / str(count) / name
        shutil.copytree(FIXTURES / name, target)
        return Workbench(target)

    return make
