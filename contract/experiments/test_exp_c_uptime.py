"""Experiment (c): uptime sent as seconds, shown as the boot time (rule 8.2).

Claim: with dev_cla "uptime" and a template that subtracts the seconds from now(),
Home Assistant shows the boot time and the device needs no clock.

Verdict: TRUE. Extra observations: jitter below one minute is suppressed, and a null
uptime keeps the previous value with a warning (c5). See docs/EXPERIMENTS.md.
"""

from __future__ import annotations

from exp_common import STATE_TOPIC, UPTIME, problems, sample, sample_without

BOOT = "2026-12-23T12:00:00+00:00"


async def test_c1_uptime_template_gives_boot_time(dev, freezer, caplog):
    freezer.move_to("2026-12-24 12:00:00+00:00")
    await dev.publish(STATE_TOPIC, sample(uptime=86400))
    assert dev.state(UPTIME) == BOOT
    assert dev.attributes(UPTIME)["device_class"] == "uptime"
    assert "unit_of_measurement" not in dev.attributes(UPTIME)
    assert problems(caplog) == []


async def test_c2_drift_is_suppressed(dev, freezer):
    """+300 s wall clock but only +297 s of uptime: the boot time does not move."""
    freezer.move_to("2026-12-24 12:00:00+00:00")
    await dev.publish(STATE_TOPIC, sample(uptime=86400))
    freezer.move_to("2026-12-24 12:05:00+00:00")
    await dev.publish(STATE_TOPIC, sample(uptime=86400 + 297))
    assert dev.state(UPTIME) == BOOT


async def test_c2b_drift_tolerance_is_just_under_a_minute(dev, freezer):
    freezer.move_to("2026-12-24 12:00:00+00:00")
    await dev.publish(STATE_TOPIC, sample(uptime=86400))
    freezer.move_to("2026-12-24 12:05:00+00:00")
    await dev.publish(STATE_TOPIC, sample(uptime=86400 + 300 - 59))
    assert dev.state(UPTIME) == BOOT
    await dev.publish(STATE_TOPIC, sample(uptime=86400 + 300 - 61))
    assert dev.state(UPTIME) == "2026-12-23T12:01:01+00:00"


async def test_c3_reboot_changes_the_value(dev, freezer):
    freezer.move_to("2026-12-24 12:00:00+00:00")
    await dev.publish(STATE_TOPIC, sample(uptime=86400))
    freezer.move_to("2026-12-24 12:05:00+00:00")
    await dev.publish(STATE_TOPIC, sample(uptime=12))
    assert dev.state(UPTIME) == "2026-12-24T12:04:48+00:00"


async def test_c4_friendly_name(dev):
    """Without "name" Home Assistant names the entity after its device class."""
    await dev.publish(STATE_TOPIC, sample())
    assert dev.attributes(UPTIME)["friendly_name"] == "Exp Device Uptime"


async def test_c5_null_uptime_keeps_the_previous_value_and_warns(dev, freezer, caplog):
    """OBSERVED: null is NOT unknown here; the int filter fails and the message is ignored.

    Harmless for the kit, where uptime is always a number, but the template of the
    plan is not null-safe.
    """
    freezer.move_to("2026-12-24 12:00:00+00:00")
    await dev.publish(STATE_TOPIC, sample(uptime=86400))
    await dev.publish(STATE_TOPIC, sample(uptime=None))
    assert dev.state(UPTIME) == BOOT
    assert any("int got invalid input 'None'" in line for line in problems(caplog))


async def test_c6_missing_uptime_key_keeps_the_previous_value_silently(dev, freezer, caplog):
    freezer.move_to("2026-12-24 12:00:00+00:00")
    await dev.publish(STATE_TOPIC, sample(uptime=86400))
    await dev.publish(STATE_TOPIC, sample_without("uptime"))
    assert dev.state(UPTIME) == BOOT
    assert problems(caplog) == []


async def test_c7_uptime_as_a_float_is_accepted(dev, freezer, caplog):
    freezer.move_to("2026-12-24 12:00:00+00:00")
    await dev.publish(STATE_TOPIC, '{"rssi":-61,"restart_reason":"power_on","uptime":86400.7,"temperature":22.4}')
    assert dev.state(UPTIME) == BOOT
    assert problems(caplog) == []
