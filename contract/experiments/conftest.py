"""Fixtures of the experiments."""

from __future__ import annotations

import pytest

from exp_common import AVAILABILITY_TOPIC, BASE_M, TOPIC, dumps, rssi_enabled


@pytest.fixture
async def dev(ha_device_factory):
    """The class M base device, discovered and reported online.

    rssi is enabled so that its state can be observed; everything else is base_m.json.
    """
    device = await ha_device_factory(TOPIC, dumps(rssi_enabled(BASE_M)))
    await device.publish(AVAILABILITY_TOPIC, "online")
    return device
