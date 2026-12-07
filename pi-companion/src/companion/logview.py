"""All the robot's logs in one place, for the panel's Logs page (2026-12-07).

Sources:
  pi       the companion's own log (logs/companion.log, local time)
  head     the head's recent log (GET /api/log: Arduino lines, milliseconds since the head started)
  body     the body's recent log (GET /api/log: ESP-IDF lines, milliseconds since the body started)
  power    the head's power, a reading a minute (logs/head_power.csv, local time)
  latency  the Pi's timings (logs/latency.jsonl, UTC)

Time sync: every entry gets `ts`, seconds since the epoch on the Pi's clock, where that can be known. The Pi's
files carry their own times (local or UTC, both converted). The devices count from their start: the Pi reads
a device's uptime (/api/status) right before its log and so knows when it started by the Pi's clock (to
within the round trip, ~50 ms); its lines are moved onto the Pi's clock from that. `up_ms` keeps the
device's own count.
"""

from __future__ import annotations

import asyncio
import json
import re
import time
from collections.abc import Callable
from dataclasses import asdict, dataclass
from datetime import datetime
from pathlib import Path
from typing import Any

from companion.stackchan import device_web
from companion.stackchan.power import FIELDS as POWER_FIELDS
from companion.stackchan.power import describe as describe_power

SOURCES = ("pi", "head", "body", "power", "latency")
MAX_LINES = 5000
TAIL_BYTES = 600_000  # read at most this much of the end of a file (latency.jsonl grows large)

_ANSI = re.compile(r"\x1b\[[0-9;]*m")
_PI_LINE = re.compile(r"^(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d)\.(\d{3}) (\w+)\s+(.*)$")
# Arduino: "[  12345][I][App.cpp:160] begin(): [App] text"
_ARDUINO_LINE = re.compile(r"^\[\s*(\d+)\]\[([VDIWEN])\]\[[^\]]*\] [^ ]*?\(\): (.*)$")
# ESP-IDF: "I (12345) tag: text"
_IDF_LINE = re.compile(r"^([VDIWE]) \((\d+)\) ([^:]+): ?(.*)$")
_LEVELS = {"DEBUG": "D", "INFO": "I", "WARNING": "W", "ERROR": "E", "CRITICAL": "E", "N": "E", "V": "D"}


@dataclass
class Entry:
    src: str
    ts: float | None  # the Pi's clock (epoch seconds); None if not known
    level: str  # D, I, W or E
    text: str
    up_ms: int | None = None  # a device's own clock (ms since it started)


# ------------------------------------------------------------------ files on the Pi


def read_tail(path: Path, max_bytes: int = TAIL_BYTES) -> list[str]:
    """The last lines of a file (at most max_bytes of it; the first, cut line is dropped)."""
    try:
        with path.open("rb") as f:
            f.seek(0, 2)
            size = f.tell()
            f.seek(max(0, size - max_bytes))
            data = f.read()
    except OSError:
        return []
    lines = data.decode("utf-8", errors="replace").splitlines()
    if size > max_bytes and lines:
        lines = lines[1:]
    return lines


def read_tail_rotated(path: Path, max_bytes: int = TAIL_BYTES) -> list[str]:
    """As read_tail, reaching back into path.1 when the file was rotated not long ago."""
    lines = read_tail(path, max_bytes)
    try:
        short = max_bytes - path.stat().st_size
    except OSError:
        short = 0
    if short > 0:
        lines = read_tail(path.with_name(path.name + ".1"), short) + lines
    return lines


def parse_pi(lines: list[str]) -> list[Entry]:
    out: list[Entry] = []
    for line in lines:
        m = _PI_LINE.match(line)
        if m is None:
            if out and line.strip():  # a traceback: belongs to the line before
                out[-1].text += "\n" + line
            continue
        stamp = datetime.strptime(m.group(1), "%Y-%m-%d %H:%M:%S").timestamp() + int(m.group(2)) / 1000
        out.append(Entry("pi", stamp, _LEVELS.get(m.group(3), "I"), m.group(4)))
    return out


def parse_power(lines: list[str]) -> list[Entry]:
    out: list[Entry] = []
    for line in lines:
        parts = line.split(",")
        if len(parts) != len(POWER_FIELDS) + 1 or parts[0] == "time":
            continue
        try:
            stamp = datetime.fromisoformat(parts[0]).timestamp()
        except ValueError:
            continue
        reading: dict[str, Any] = {}
        for name, value in zip(POWER_FIELDS, parts[1:], strict=True):
            if value:
                reading[name] = bool(int(value)) if name == "charging" else int(value)
        usb = reading.get("usb_mv")
        level = "W" if isinstance(usb, int) and usb < 4200 else "I"
        out.append(Entry("power", stamp, level, describe_power(reading)))
    return out


def parse_latency(lines: list[str]) -> list[Entry]:
    out: list[Entry] = []
    for line in lines:
        try:
            rec = json.loads(line)
            stamp = datetime.fromisoformat(rec["ts"]).timestamp()
        except (ValueError, KeyError, TypeError):
            continue
        event = rec.get("event", "?")
        if "dur_ms" in rec:
            text = f"{event} {rec['dur_ms']} ms"
        else:
            rest = {k: v for k, v in rec.items() if k not in ("ts", "kind", "event")}
            text = f"{event} {json.dumps(rest, ensure_ascii=False)}" if rest else str(event)
        out.append(Entry("latency", stamp, "I", text))
    return out


# ------------------------------------------------------------------ the devices


def parse_device(src: str, text: str, started_at: float | None) -> list[Entry]:
    """A device's /api/log; started_at: when it started by the Pi's clock (None: times not known)."""
    out: list[Entry] = []
    for raw in text.splitlines():
        line = _ANSI.sub("", raw).rstrip()
        if not line:
            continue
        m = _ARDUINO_LINE.match(line)
        if m is not None:
            ms, level, msg = int(m.group(1)), m.group(2), m.group(3)
        else:
            m = _IDF_LINE.match(line)
            if m is None:
                if out:
                    out[-1].text += "\n" + line
                else:
                    out.append(Entry(src, None, "I", line))
                continue
            level, ms, msg = m.group(1), int(m.group(2)), f"[{m.group(3)}] {m.group(4)}"
        stamp = started_at + ms / 1000 if started_at is not None else None
        out.append(Entry(src, stamp, _LEVELS.get(level, level), msg, ms))
    return out


Getter = Callable[[str, float], tuple[int, bytes]]


def fetch_device(
    src: str, base: str | None, get: Getter = device_web.get
) -> tuple[list[Entry], dict[str, Any]]:
    """Blocking (for asyncio.to_thread): the device's log on the Pi's clock, and how the clock was found."""
    if base is None:
        return [], {"ok": False, "error": "not connected"}
    t0 = time.time()
    code, body = get(f"{base}/api/status", 4.0)
    t1 = time.time()
    started_at: float | None = None
    info: dict[str, Any] = {"ok": True}
    if code == 200:
        try:
            up = json.loads(body).get("uptime_ms")
        except (ValueError, AttributeError):
            up = None
        if isinstance(up, int):
            started_at = (t0 + t1) / 2 - up / 1000
            info["started_at"] = started_at
            info["sync_error_ms"] = round((t1 - t0) * 500)  # half the round trip
    code, body = get(f"{base}/api/log", 6.0)
    if code == 404:
        return [], {"ok": False, "error": "this firmware keeps no log (update it)"}
    if code != 200:
        return [], {"ok": False, "error": f"no log (HTTP {code})" if code else "not reachable"}
    if started_at is None:
        info["error"] = "its clock is not known: times not synced"
    return parse_device(src, body.decode("utf-8", errors="replace"), started_at), info


# ------------------------------------------------------------------ all together


async def collect(
    sources: list[str], log_dir: Path, bases: dict[str, str | None], limit: int = 1000
) -> dict[str, Any]:
    """The newest `limit` entries of each chosen source, and per source: ok, error, count, its clock."""
    limit = max(1, min(int(limit), MAX_LINES))
    wanted = [s for s in SOURCES if s in sources]
    result: dict[str, Any] = {"now": time.time(), "sources": {}, "entries": []}
    jobs: dict[str, Any] = {}
    for src in wanted:
        if src in ("head", "body"):
            jobs[src] = asyncio.to_thread(fetch_device, src, bases.get(src))
        else:
            jobs[src] = asyncio.to_thread(_read_file_source, src, log_dir, limit)
    done = await asyncio.gather(*jobs.values(), return_exceptions=True)
    for src, got in zip(jobs, done, strict=True):
        if isinstance(got, BaseException):
            result["sources"][src] = {"ok": False, "error": str(got), "count": 0}
            continue
        entries, info = got
        entries = entries[-limit:]
        info["count"] = len(entries)
        result["sources"][src] = info
        result["entries"].extend(asdict(e) for e in entries)
    return result


def _read_file_source(src: str, log_dir: Path, limit: int) -> tuple[list[Entry], dict[str, Any]]:
    if src == "pi":
        path, parse = log_dir / "companion.log", parse_pi
    elif src == "power":
        path, parse = log_dir / "head_power.csv", parse_power
    else:
        path, parse = log_dir / "latency.jsonl", parse_latency
    if not path.exists():
        return [], {"ok": False, "error": f"no {path.name} yet"}
    # Roughly 200 bytes a line is plenty for `limit` lines (and never the whole of a large file).
    entries = parse(read_tail_rotated(path, min(TAIL_BYTES * 4, max(TAIL_BYTES, limit * 250))))
    return entries, {"ok": True}
