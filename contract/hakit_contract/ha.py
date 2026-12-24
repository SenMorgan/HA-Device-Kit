"""Pytest plugin: drive one MQTT device against real Home Assistant core code.

Registered through the ``pytest11`` entry point. Everything here runs inside the
``hass`` test instance of ``pytest-homeassistant``; no broker and no network are used.

Home Assistant modules are imported inside the functions, never at module level:
pytest loads this plugin before ``pytest_homeassistant.plugins``, which must be the
first to import the recorder (it patches it and asserts that nobody was earlier).
"""

from __future__ import annotations

from collections.abc import AsyncGenerator, Awaitable, Callable
import json
from pathlib import Path
from typing import TYPE_CHECKING, Any

import pytest

from .contract import ContractError, DeviceContract, find_contract_folders

if TYPE_CHECKING:
    from homeassistant.core import HomeAssistant
    from homeassistant.helpers import device_registry as dr


# Warnings raised inside Home Assistant core and its dependencies, not by a device contract.
_FOREIGN_WARNINGS = (
    "ignore:Inheritance class HomeAssistantApplication:DeprecationWarning",
    "ignore:.asyncio.iscoroutinefunction. is deprecated:DeprecationWarning",
    "ignore:It is recommended to use web.AppKey",
)


@pytest.hookimpl(tryfirst=True)
def pytest_configure(config: pytest.Config) -> None:
    """Make a contract folder work without settings of its own.

    The fixtures of pytest-homeassistant are coroutines, so pytest-asyncio must run in "auto"
    mode; this sets it unless the command line chose a mode. A pytest.ini is still welcome
    (it marks the root of the contract tests) but no longer has to repeat these lines.
    """
    if config.getoption("asyncio_mode", None) is None:
        config.option.asyncio_mode = "auto"
    for line in _FOREIGN_WARNINGS:
        config.addinivalue_line("filterwarnings", line)


def pytest_generate_tests(metafunc: pytest.Metafunc) -> None:
    """Run every test that uses a contract once per contract folder next to the test file.

    The folder of the test file is a contract if it holds expected.yaml; so is each of its
    direct subfolders that does (variants such as contract/no_inputs/).
    """
    if "contract_folder" not in metafunc.fixturenames:
        return
    start = Path(metafunc.module.__file__).parent
    folders = find_contract_folders(start)
    if folders:
        ids = ["contract" if folder == start else folder.name for folder in folders]
        metafunc.parametrize("contract_folder", folders, ids=ids)
    else:
        metafunc.parametrize("contract_folder", [None], ids=["no-contract"])


@pytest.fixture
def contract(contract_folder: Path | None, request: pytest.FixtureRequest) -> DeviceContract:
    """The contract of the folder under test (see pytest_generate_tests)."""
    if contract_folder is None:
        pytest.fail(f"no expected.yaml in {request.path.parent} or its subfolders", pytrace=False)
    try:
        return DeviceContract.load(contract_folder)
    except ContractError as error:
        pytest.fail(str(error), pytrace=False)


class HaDevice:
    """One MQTT device as Home Assistant sees it."""

    def __init__(
        self,
        hass: HomeAssistant,
        freezer: Any,
        mqtt_client_mock: Any,
        topic: str,
        payload: str,
        contract: DeviceContract | None = None,
    ) -> None:
        self.hass = hass
        self.topic = topic
        self.payload = payload
        self.contract = contract
        self._freezer = freezer
        self._mqtt_client_mock = mqtt_client_mock

    @property
    def device_identifier(self) -> str:
        """The first identifier in the ``dev`` block of the current payload."""
        config = json.loads(self.payload)
        device = config.get("dev") or config.get("device") or {}
        ids = device.get("ids") or device.get("identifiers")
        return ids if isinstance(ids, str) else ids[0]

    async def discover(self, payload: str | None = None, replay: bool = False) -> None:
        """Deliver the discovery payload and let Home Assistant process it.

        The device publishes it retained, but a broker forwards a live publish to an
        existing subscriber with the retain flag cleared, so that is the default here.
        ``replay=True`` delivers it flagged as retained, as the broker does when Home
        Assistant subscribes (start-up, reconnect). Home Assistant ignores a second
        retained-flagged message on a topic it already got one for, so a replay
        cannot be used to test an update.
        """
        if payload is not None:
            self.payload = payload
        await self.publish(self.topic, self.payload, retain=replay)

    async def publish(self, topic: str, payload: str, retain: bool = False) -> None:
        """Deliver one message to Home Assistant as if the broker had sent it."""
        self.publish_nowait(topic, payload, retain)
        await self.hass.async_block_till_done()

    def publish_nowait(self, topic: str, payload: str, retain: bool = False) -> None:
        """Deliver a message without yielding to the event loop (back-to-back messages)."""
        from pytest_homeassistant.common import async_fire_mqtt_message  # noqa: PLC0415

        async_fire_mqtt_message(self.hass, topic, payload, 0, retain)

    async def advance(self, seconds: float) -> None:
        """Move the frozen clock forward and fire the timers that became due."""
        from homeassistant.util import dt as dt_util  # noqa: PLC0415
        from pytest_homeassistant.common import async_fire_time_changed  # noqa: PLC0415

        self._freezer.tick(seconds)
        async_fire_time_changed(self.hass, dt_util.utcnow())
        await self.hass.async_block_till_done()

    async def remove(self) -> None:
        """Remove the device the way a firmware does: empty retained discovery payload.

        Delivered without the retain flag, like every live publish (see discover).
        """
        await self.publish(self.topic, "")

    async def call(self, service: str, entity_id: str, **data: Any) -> None:
        """Call a service ("switch.turn_on") on one entity and wait until it is done."""
        domain, name = service.split(".", 1)
        await self.hass.services.async_call(domain, name, {"entity_id": entity_id, **data}, blocking=True)
        await self.hass.async_block_till_done()

    def published(self, topic: str) -> list[tuple[str, int, bool]]:
        """(payload, qos, retain) of every message Home Assistant sent to the topic, in order."""
        out = []
        for call in self._mqtt_client_mock.publish.call_args_list:
            sent_topic, payload, qos, retain = call.args[:4]
            if sent_topic == topic:
                if isinstance(payload, (bytes, bytearray)):
                    payload = payload.decode("utf-8")
                out.append(("" if payload is None else str(payload), qos, retain))
        return out

    def registry_entry(self, entity_id: str) -> Any:
        from homeassistant.helpers import entity_registry as er  # noqa: PLC0415

        return er.async_get(self.hass).async_get(entity_id)

    def state(self, entity_id: str) -> str | None:
        """Return the state string, or None when the entity has no state object."""
        state = self.hass.states.get(entity_id)
        return None if state is None else state.state

    def attributes(self, entity_id: str) -> dict[str, Any]:
        state = self.hass.states.get(entity_id)
        return {} if state is None else dict(state.attributes)

    def device_entry(self) -> dr.DeviceEntry | None:
        from homeassistant.helpers import device_registry as dr  # noqa: PLC0415

        devices = dr.async_get(self.hass).async_get_devices(
            identifiers={("mqtt", self.device_identifier)}
        )
        return devices[0] if devices else None

    def entity_ids(self) -> set[str]:
        """Entity ids of all registry entries that belong to the device."""
        from homeassistant.helpers import entity_registry as er  # noqa: PLC0415

        device = self.device_entry()
        if device is None:
            return set()
        registry = er.async_get(self.hass)
        return {
            entry.entity_id
            for entry in er.async_entries_for_device(
                registry, device.id, include_disabled_entities=True
            )
        }

    def unique_id(self, entity_id: str) -> str:
        from homeassistant.helpers import entity_registry as er  # noqa: PLC0415

        entry = er.async_get(self.hass).async_get(entity_id)
        assert entry is not None, f"{entity_id} is not in the entity registry"
        return entry.unique_id


HaDeviceFactory = Callable[..., Awaitable[HaDevice]]


@pytest.fixture
async def ha_device_factory(
    hass: HomeAssistant,
    mock_hass_config: None,
    mqtt_mock_entry: Callable[[], Awaitable[Any]],
    mqtt_client_mock: Any,
    freezer: Any,
) -> AsyncGenerator[HaDeviceFactory]:
    """Return ``factory(topic, payload, discover=True)`` creating HaDevice objects.

    The MQTT integration is set up on the first call. A test that needs the recorder
    requests ``recorder_mock`` before this fixture. ``mock_hass_config`` replaces the
    read of ``configuration.yaml`` by an empty configuration, so a project needs no
    Home Assistant configuration folder.
    """
    started = False

    async def factory(topic: str, payload: str, discover: bool = True,
                      contract: DeviceContract | None = None) -> HaDevice:
        nonlocal started
        if not started:
            await mqtt_mock_entry()
            started = True
        device = HaDevice(hass, freezer, mqtt_client_mock, topic, payload, contract)
        if discover:
            await device.discover()
        return device

    yield factory

    # Leave nothing running: pytest-homeassistant fails a test that leaves a timer
    # behind. Unloading MQTT cancels the entity timers (exp_aft). The client's one-second
    # housekeeping timer stops only when paho reports the socket as closed, which the
    # mocked paho client never does by itself, so report it here.
    if started:
        from unittest.mock import Mock  # noqa: PLC0415

        for entry in hass.config_entries.async_entries("mqtt"):
            await hass.config_entries.async_unload(entry.entry_id)
        mqtt_client_mock.on_socket_close(
            mqtt_client_mock, None, Mock(fileno=Mock(return_value=-1))
        )
        await hass.async_block_till_done()


@pytest.fixture
async def ha_device(ha_device_factory: HaDeviceFactory, contract: DeviceContract) -> HaDevice:
    """The device of the contract folder, with Home Assistant running and nothing announced yet."""
    return await ha_device_factory(contract.discovery_topic, contract.payload, discover=False, contract=contract)
