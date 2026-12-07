"""Timestamped latency instrumentation.

Measure first, optimize later. Pipeline stages ``mark()`` named events per
conversational turn; ``interval()`` turns two marks into a duration. Every
record is appended to a JSONL file so latency can be analysed offline, and a
small in-memory window feeds live summaries (p50/p95).

The file is rotated by size (as companion.log is): past `max_bytes` it becomes latency.jsonl.1, the older
ones move up to .2 .. .`backups`, and the oldest is dropped. About 6 MB a day with the link pings running.
"""

from __future__ import annotations

import json
import logging
import statistics
import time
from collections import defaultdict, deque
from collections.abc import Callable
from datetime import UTC, datetime
from pathlib import Path
from typing import Any, TextIO

log = logging.getLogger(__name__)

# Canonical event names for the speech pipeline (Milestones 5-7).
VOICE_DETECTED = "voice_detected"
END_OF_SPEECH = "end_of_speech"
STT_PARTIAL = "stt_partial"
STT_COMPLETE = "stt_complete"
CLAUDE_REQUEST = "claude_request_start"
CLAUDE_FIRST_TOKEN = "claude_first_token"
TTS_REQUEST = "tts_first_request"
TTS_FIRST_AUDIO = "tts_first_audio"
PLAYBACK_START = "playback_first_audio"
EMOTION_FIRST = "emotion_first_update"
STACKCHAN_FIRST_MOVE = "stackchan_first_movement"

# Link metrics available from Milestone 1 (head) and Milestone 1.2 (body display).
BODY_CONNECTED = "body_connected"
BODY_RTT = "body_rtt"
STACKCHAN_CONNECTED = "stackchan_connected"
STACKCHAN_RTT = "stackchan_rtt"

_WINDOW = 200


class LatencyTracker:
    def __init__(
        self,
        path: Path | None = None,
        enabled: bool = True,
        clock: Callable[[], float] = time.monotonic,
        max_bytes: int = 5_000_000,
        backups: int = 6,
    ) -> None:
        self.enabled = enabled
        self._path = path
        self._max_bytes = max_bytes
        self._backups = backups
        self._clock = clock
        self._marks: dict[tuple[str | None, str], float] = {}
        self._samples: dict[str, deque[float]] = defaultdict(lambda: deque(maxlen=_WINDOW))
        self._file: TextIO | None = None
        if enabled and path is not None:
            path.parent.mkdir(parents=True, exist_ok=True)
            self._file = path.open("a", buffering=1, encoding="utf-8")

    def close(self) -> None:
        if self._file:
            self._file.close()
            self._file = None

    def now_ms(self) -> float:
        return self._clock() * 1000.0

    def mark(self, event: str, turn: str | None = None, **fields: Any) -> float:
        """Record that `event` happened now. Returns the monotonic timestamp in ms."""
        ts = self.now_ms()
        if not self.enabled:
            return ts
        self._marks[(turn, event)] = ts
        self._write({"kind": "mark", "event": event, "turn": turn, "mono_ms": round(ts, 3), **fields})
        return ts

    def interval(self, name: str, start: str, end: str, turn: str | None = None) -> float | None:
        """Duration between two marks of the same turn, recorded under `name`."""
        t0 = self._marks.get((turn, start))
        t1 = self._marks.get((turn, end))
        if t0 is None or t1 is None:
            return None
        return self.record(name, t1 - t0, turn=turn, start=start, end=end)

    def record(self, name: str, dur_ms: float, **fields: Any) -> float:
        """Record a directly measured duration (e.g. a ping round trip)."""
        if self.enabled:
            self._samples[name].append(dur_ms)
            self._write({"kind": "duration", "event": name, "dur_ms": round(dur_ms, 3), **fields})
        return dur_ms

    def summary(self) -> dict[str, dict[str, float]]:
        out: dict[str, dict[str, float]] = {}
        for name, samples in self._samples.items():
            if not samples:
                continue
            ordered = sorted(samples)
            out[name] = {
                "count": len(ordered),
                "last": samples[-1],
                "p50": statistics.median(ordered),
                "p95": ordered[min(len(ordered) - 1, round(0.95 * (len(ordered) - 1)))],
            }
        return out

    def _write(self, record: dict[str, Any]) -> None:
        if self._file is None:
            return
        record = {"ts": datetime.now(UTC).isoformat(timespec="milliseconds"), **record}
        try:
            if self._max_bytes > 0 and self._file.tell() >= self._max_bytes:
                self._rotate()
            self._file.write(json.dumps(record, separators=(",", ":")) + "\n")
        except OSError as exc:  # never let instrumentation break the assistant
            log.warning("latency log write failed: %s", exc)

    def _rotate(self) -> None:
        assert self._file is not None and self._path is not None
        self._file.close()
        path = self._path
        path.with_name(f"{path.name}.{self._backups}").unlink(missing_ok=True)
        for i in range(self._backups - 1, 0, -1):
            older = path.with_name(f"{path.name}.{i}")
            if older.exists():
                older.rename(path.with_name(f"{path.name}.{i + 1}"))
        if self._backups > 0:
            path.rename(path.with_name(f"{path.name}.1"))
        else:
            path.unlink(missing_ok=True)
        self._file = path.open("a", buffering=1, encoding="utf-8")
