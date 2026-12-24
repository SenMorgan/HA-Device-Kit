"""Recorder helpers of the migration experiment (history and long-term statistics)."""

from __future__ import annotations

from datetime import datetime, timedelta
from functools import partial
from typing import Any

from homeassistant.components.recorder import get_instance
from homeassistant.components.recorder.history import state_changes_during_period
from homeassistant.components.recorder.statistics import validate_statistics
from homeassistant.core import HomeAssistant
from homeassistant.util import dt as dt_util
from pytest_homeassistant.common import async_fire_time_changed
from pytest_homeassistant.components.recorder.common import (
    async_wait_recording_done,
    do_adhoc_statistics,
    statistics_during_period,
)

DAY = "2026-12-24"


def moment(clock: str) -> datetime:
    """'12:05:10' -> an aware UTC datetime on the experiment day."""
    return datetime.fromisoformat(f"{DAY}T{clock}+00:00")


async def at(hass: HomeAssistant, freezer: Any, clock: str) -> None:
    """Jump the frozen clock to a wall-clock time and fire the timers that became due."""
    freezer.move_to(moment(clock))
    async_fire_time_changed(hass, dt_util.utcnow())
    await hass.async_block_till_done()


async def history(hass: HomeAssistant, entity_id: str) -> list[str]:
    """Every recorded state of the entity id on the experiment day, oldest first."""
    await async_wait_recording_done(hass)
    result = await get_instance(hass).async_add_executor_job(
        partial(
            state_changes_during_period,
            hass,
            moment("00:00:00"),
            moment("23:59:59"),
            entity_id,
            include_start_time_state=False,
        )
    )
    return [state.state for state in result.get(entity_id, [])]


def numbers(states: list[str]) -> list[float]:
    """The numeric states, without unknown/unavailable."""
    values = []
    for state in states:
        try:
            values.append(float(state))
        except ValueError:
            continue
    return values


async def compile_statistics(hass: HomeAssistant, *period_starts: str) -> None:
    """Compile the 5-minute statistics of the given period starts ('12:05:00')."""
    await async_wait_recording_done(hass)
    for clock in period_starts:
        do_adhoc_statistics(hass, start=moment(clock))
        await async_wait_recording_done(hass)


async def statistics(hass: HomeAssistant, statistic_id: str) -> list[dict[str, Any]]:
    """The 5-minute rows of one statistic id on the experiment day."""
    result = await get_instance(hass).async_add_executor_job(
        partial(
            statistics_during_period,
            hass,
            moment("00:00:00"),
            moment("23:59:59") + timedelta(seconds=1),
            {statistic_id},
            "5minute",
        )
    )
    return result.get(statistic_id, [])


def means(rows: list[dict[str, Any]]) -> list[float]:
    return [round(row["mean"], 3) for row in rows]


async def statistics_issues(hass: HomeAssistant) -> dict[str, list[str]]:
    """Statistic id -> issue types, as Developer tools > Statistics would list them."""
    issues = await get_instance(hass).async_add_executor_job(validate_statistics, hass)
    return {
        statistic_id: sorted(issue.type for issue in found)
        for statistic_id, found in issues.items()
    }
