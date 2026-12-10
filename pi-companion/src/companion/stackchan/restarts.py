"""Why the head restarted (2026-12-05): it hung overnight and left nothing to go on.

When the head starts a session within a few minutes of booting, the Pi asks its page
(``GET http://<head>/api/status``) and logs what the firmware's RunLog kept: the reset reason, the
previous run (how long, Wi-Fi and the link at the end) and the crash dump (task, program counter,
backtrace: decode on the Mac with the firmware's ELF and ``xtensa-esp32s3-elf-addr2line``). The head
erases the dump once read (2026-12-06), so it comes only with the start right after the crash. After a
task-watchdog reset the head also names the tasks that starved (2026-12-09).
"""

from __future__ import annotations

import asyncio
import json
import logging
from typing import Any

from companion.stackchan import device_web

log = logging.getLogger(__name__)

FRESH_START_MS = 5 * 60 * 1000  # a session this soon after boot: the head restarted


def describe(status: dict[str, Any]) -> str | None:
    """One log line from the head's status, or None if it has been up a while (just a reconnect)."""
    uptime = status.get("uptime_ms")
    if not isinstance(uptime, int) or uptime > FRESH_START_MS:
        return None
    text = f"the head restarted: {status.get('reset_reason', 'unknown reason')}"
    prev = status.get("previous_run")
    if isinstance(prev, dict):
        hours = (prev.get("uptime_s") or 0) / 3600
        link = "up" if prev.get("link") else f"down {round((prev.get('link_down_s') or 0) / 60)} min"
        text += (
            f"; the previous run lasted {hours:.1f} h (Wi-Fi {'up' if prev.get('wifi') else 'down'}, "
            f"Pi link {link}, rssi {prev.get('rssi')}, least free heap {prev.get('min_heap')})"
        )
    crash = status.get("crash_dump")
    if isinstance(crash, dict):
        if crash.get("task"):
            text += (
                f"; crash dump: task {crash.get('task')} at {crash.get('pc')}, backtrace "
                f"{' '.join(crash.get('backtrace') or [])} (build {crash.get('elf_sha')})"
            )
        # A task-watchdog reset (2026-12-09): the dump's task is only what happened to be running; these
        # are the tasks that did not feed the watchdog ("IDLE0 (CPU 0)": core 0 had no idle time for 30 s).
        if crash.get("starved"):
            text += f"; starved: {crash['starved']}"
    return text


def _get(url: str) -> dict[str, Any] | None:
    code, body = device_web.get(url, 4.0)
    if code != 200:
        return None
    try:
        data = json.loads(body)
    except ValueError:
        return None
    return data if isinstance(data, dict) else None


async def log_head_start(session: Any) -> None:
    """On a head session: its /api/status (HTTPS and the Pi's cookie when paired)."""
    base = device_web.base(session)
    if base is None:
        return
    status = await asyncio.to_thread(_get, f"{base}/api/status")
    if status is None:
        return
    text = describe(status)
    if text:
        expected = status.get("reset_reason") in ("power on", "software restart")
        log.log(logging.INFO if expected else logging.WARNING, "%s", text)
