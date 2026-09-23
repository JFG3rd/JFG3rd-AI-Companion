"""Pi <-> StackChan WebSocket protocol, version 1 (see PROTOCOL.md).

Compatibility rules (both endpoints):
* unknown fields are ignored;
* unknown message types are ignored, never an error or a disconnect;
* ``request_id`` is optional and only used where a reply must be correlated.
"""

from __future__ import annotations

import itertools
import json
import math
import time
from dataclasses import dataclass
from enum import StrEnum
from typing import Any

PROTOCOL_VERSION = 1
PROTOCOL_MIN = 1
PROTOCOL_MAX = 1


class MsgType(StrEnum):
    # StackChan -> Pi
    HELLO = "hello"
    PRESENCE = "presence"
    STATE = "state"
    DIAG = "diag"
    ACK = "ack"
    # Pi -> StackChan
    HELLO_ACK = "hello_ack"
    LOOK = "look"
    HEAD = "head"
    AUTO = "auto"
    SELFTEST = "selftest"
    GET_DIAG = "get_diag"
    # both directions
    PING = "ping"
    PONG = "pong"
    # reserved for later milestones (documented, not sent in M1)
    EMOTION = "emotion"
    GESTURE = "gesture"
    SPEECH = "speech"
    MOUTH = "mouth"


class ProtocolError(ValueError):
    pass


def decode(raw: str | bytes) -> dict[str, Any]:
    """Parse one message. Raises ProtocolError only for non-JSON or a missing type."""
    try:
        msg = json.loads(raw)
    except (json.JSONDecodeError, UnicodeDecodeError) as exc:
        raise ProtocolError(f"malformed JSON: {exc}") from exc
    if not isinstance(msg, dict):
        raise ProtocolError("message is not a JSON object")
    if not isinstance(msg.get("type"), str):
        raise ProtocolError("message has no string 'type'")
    return msg


def negotiate(peer_min: int, peer_max: int) -> int | None:
    """Highest protocol version both sides speak, or None."""
    version = min(PROTOCOL_MAX, peer_max)
    return version if version >= max(PROTOCOL_MIN, peer_min) else None


def _finite(value: float, name: str) -> float:
    value = float(value)
    if not math.isfinite(value):
        raise ValueError(f"{name} must be finite")
    return value


def _clamp(value: float, lo: float, hi: float) -> float:
    return max(lo, min(hi, value))


def look_fields(x: float, y: float) -> dict[str, float]:
    """Gaze/attention target. x: -1 left .. +1 right, y: -1 down .. +1 up. Not a servo angle."""
    return {
        "x": round(_clamp(_finite(x, "x"), -1.0, 1.0), 3),
        "y": round(_clamp(_finite(y, "y"), -1.0, 1.0), 3),
    }


def head_fields(yaw_deg: float, pitch_deg: float, speed: float = 0.5) -> dict[str, float]:
    """Explicit head pose for diagnostics / calibration / override. +yaw = robot's right, +pitch = up."""
    return {
        "yaw_deg": round(_finite(yaw_deg, "yaw_deg"), 2),
        "pitch_deg": round(_finite(pitch_deg, "pitch_deg"), 2),
        "speed": round(_clamp(_finite(speed, "speed"), 0.0, 1.0), 3),
    }


class Encoder:
    """Builds envelopes with a per-connection sequence number and a monotonic t_ms."""

    def __init__(self) -> None:
        self._seq = itertools.count(1)
        self._t0 = time.monotonic()

    def now_ms(self) -> int:
        return int((time.monotonic() - self._t0) * 1000)

    def encode(self, msg_type: str, **fields: Any) -> str:
        msg: dict[str, Any] = {"v": PROTOCOL_VERSION, "type": str(msg_type), "seq": next(self._seq)}
        msg["t_ms"] = self.now_ms()
        msg.update({k: v for k, v in fields.items() if v is not None})
        return json.dumps(msg, separators=(",", ":"))


@dataclass(frozen=True)
class Target:
    id: int
    x_mm: int
    y_mm: int
    speed_cm_s: int
    res_mm: int

    @property
    def distance_mm(self) -> float:
        return math.hypot(self.x_mm, self.y_mm)


@dataclass(frozen=True)
class Presence:
    targets: int
    active_target: int
    provisional: bool
    list: tuple[Target, ...]
    t_ms: int

    @property
    def active(self) -> Target | None:
        return next((t for t in self.list if t.id == self.active_target), None)

    @classmethod
    def from_msg(cls, msg: dict[str, Any]) -> Presence:
        items = tuple(
            Target(
                id=int(t.get("id", -1)),
                x_mm=int(t.get("x_mm", 0)),
                y_mm=int(t.get("y_mm", 0)),
                speed_cm_s=int(t.get("speed_cm_s", 0)),
                res_mm=int(t.get("res_mm", 0)),
            )
            for t in msg.get("list", [])
            if isinstance(t, dict)
        )
        return cls(
            targets=int(msg.get("targets", len(items))),
            active_target=int(msg.get("active_target", -1)),
            provisional=bool(msg.get("provisional", False)),
            list=items,
            t_ms=int(msg.get("t_ms", 0)),
        )
