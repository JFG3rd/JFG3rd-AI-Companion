from __future__ import annotations

import asyncio
import contextlib
from collections.abc import AsyncIterator
from dataclasses import dataclass
from pathlib import Path

import pytest

from companion.config import StackChanConfig
from companion.radar.target_state import TargetState
from companion.services.latency import LatencyTracker
from companion.sim.fake_body import FakeBody
from companion.sim.fake_stackchan import FakeStackChan
from companion.stackchan.protocol import Role
from companion.stackchan.state import StackChanState
from companion.stackchan.websocket import StackChanServer

REPO_ROOT = Path(__file__).resolve().parents[2]
SCHEMA_DIR = REPO_ROOT / "shared" / "protocol" / "schemas"
EXAMPLE_DIR = REPO_ROOT / "shared" / "protocol" / "examples"


@pytest.fixture
def stackchan_cfg() -> StackChanConfig:
    return StackChanConfig(listen_host="127.0.0.1", listen_port=0, ping_interval_s=0.2, request_timeout_s=2.0)


@pytest.fixture
async def server(stackchan_cfg: StackChanConfig, tmp_path: Path) -> AsyncIterator[StackChanServer]:
    latency = LatencyTracker(tmp_path / "latency.jsonl")
    srv = StackChanServer(stackchan_cfg, StackChanState(radar=TargetState(stale_after_s=3.0)), latency)
    await srv.start()
    yield srv
    await srv.stop()
    latency.close()


@dataclass
class RunningFake:
    fake: FakeStackChan
    task: asyncio.Task[None]


@dataclass
class RunningBody:
    fake: FakeBody
    task: asyncio.Task[None]


@pytest.fixture
async def fake(server: StackChanServer) -> AsyncIterator[RunningFake]:
    fake = FakeStackChan(f"ws://127.0.0.1:{server.port}/stackchan", scenario="walk", ping_interval_s=0.2)
    task = asyncio.create_task(fake.run())
    await server.wait_for_session(timeout=5)
    await asyncio.wait_for(fake.session.wait(), timeout=5)
    yield RunningFake(fake, task)
    task.cancel()
    with contextlib.suppress(asyncio.CancelledError, Exception):
        await task


@pytest.fixture
async def fake_body(server: StackChanServer) -> AsyncIterator[RunningBody]:
    body = FakeBody(f"ws://127.0.0.1:{server.port}/stackchan", telemetry_hz=5.0, ping_interval_s=0.2)
    task = asyncio.create_task(body.run())
    await server.wait_for_session(timeout=5, role=Role.BODY)
    await asyncio.wait_for(body.session.wait(), timeout=5)
    yield RunningBody(body, task)
    task.cancel()
    with contextlib.suppress(asyncio.CancelledError, Exception):
        await task
