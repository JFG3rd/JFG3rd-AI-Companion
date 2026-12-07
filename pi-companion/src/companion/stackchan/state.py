"""What the Pi currently knows about each connected device (see ``Role``)."""

from __future__ import annotations

import time
from dataclasses import dataclass, field
from typing import Any

from companion.radar.target_state import TargetState


@dataclass
class DeviceInfo:
    device_id: str
    firmware: str
    protocol: int
    caps: tuple[str, ...] = ()
    role: str = "head"


@dataclass(kw_only=True)
class DeviceState:
    """Link facts every device has. Persistent per role: survives reconnects and replacements."""

    connected: bool = False
    session: bool = False  # hello / hello_ack completed
    device: DeviceInfo | None = None
    connected_at: float | None = None
    last_seen: float | None = None
    rtt_ms: float | None = None
    connections: int = 0

    def on_connect(self) -> None:
        self.connected = True
        self.session = False
        self.connected_at = time.monotonic()
        self.connections += 1

    def on_disconnect(self) -> None:
        self.connected = False
        self.session = False
        self.rtt_ms = None

    def touch(self) -> None:
        self.last_seen = time.monotonic()

    def link_snapshot(self) -> dict[str, Any]:
        return {
            "connected": self.connected,
            "session": self.session,
            "device": self.device.device_id if self.device else None,
            "firmware": self.device.firmware if self.device else None,
            "rtt_ms": None if self.rtt_ms is None else round(self.rtt_ms, 1),
        }

    def snapshot(self) -> dict[str, Any]:
        """Flat summary for the CLI `status` command and logs."""
        return self.link_snapshot()


@dataclass(kw_only=True)
class StackChanState(DeviceState):
    """The head. Owns the radar summary: the LD2450 is wired to the StackChan."""

    radar: TargetState = field(default_factory=TargetState)
    last_state: dict[str, Any] = field(default_factory=dict)
    last_diag: dict[str, Any] = field(default_factory=dict)

    def on_disconnect(self) -> None:
        super().on_disconnect()
        self.radar.clear()

    def snapshot(self) -> dict[str, Any]:
        active = self.radar.active
        head = self.last_state.get("head", {})
        radar_diag = self.last_diag.get("radar", {})
        return {
            **self.link_snapshot(),
            "owner": self.last_state.get("owner"),
            "idle": self.last_state.get("idle"),
            "head": f"yaw {head.get('yaw_deg')} pitch {head.get('pitch_deg')}" if head else None,
            "torque": self.last_state.get("torque"),
            "selftest": self.last_state.get("selftest"),
            "radar": radar_diag.get("status"),
            "radar_hz": radar_diag.get("frame_rate_hz"),
            "targets": self.radar.latest.targets if self.radar.latest and not self.radar.is_stale else 0,
            "active": None if active is None else f"#{active.id} x={active.x_mm} y={active.y_mm} mm",
        }


HeadState = StackChanState


@dataclass(kw_only=True)
class BodyState(DeviceState):
    """The ESP32-P4 body display: screen, card, keycaps and privacy switch."""

    last_body_state: dict[str, Any] = field(default_factory=dict)
    last_touch: dict[str, Any] | None = None
    touches: int = 0
    last_button: dict[str, Any] | None = None
    buttons: int = 0
    privacy: bool | None = None  # None = unknown (never reported, or disconnected)

    def on_disconnect(self) -> None:
        super().on_disconnect()
        self.privacy = None  # the body owns the switch; unknown while it is away

    def snapshot(self) -> dict[str, Any]:
        s = self.last_body_state
        touch = self.last_touch
        button = self.last_button
        return {
            **self.link_snapshot(),
            "screen": s.get("screen"),
            "emotion": s.get("emotion"),
            "card": s.get("card_id"),
            "fps": s.get("fps"),
            "net": s.get("net"),
            "ip": s.get("ip"),
            "privacy": self.privacy,
            "volume": s.get("volume"),  # shared with the Pi's `volume`: the last change wins
            "volume_max": s.get("volume_max"),  # the speaker maximum (2026-12-07)
            "muted": s.get("muted"),  # the body's own speaker switch
            "touches": self.touches,
            "last_touch": f"{touch.get('gesture')} {touch.get('region')}" if touch else None,
            "last_button": f"{button.get('key')} {button.get('action')}" if button else None,
        }
