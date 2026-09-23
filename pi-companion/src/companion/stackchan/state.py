"""What the Pi currently knows about the StackChan."""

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


@dataclass
class StackChanState:
    radar: TargetState = field(default_factory=TargetState)
    connected: bool = False
    session: bool = False  # hello / hello_ack completed
    device: DeviceInfo | None = None
    connected_at: float | None = None
    last_seen: float | None = None
    rtt_ms: float | None = None
    last_state: dict[str, Any] = field(default_factory=dict)
    last_diag: dict[str, Any] = field(default_factory=dict)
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
        self.radar.clear()

    def touch(self) -> None:
        self.last_seen = time.monotonic()

    def snapshot(self) -> dict[str, Any]:
        """Flat summary for the CLI `status` command and logs."""
        active = self.radar.active
        head = self.last_state.get("head", {})
        radar_diag = self.last_diag.get("radar", {})
        return {
            "connected": self.connected,
            "session": self.session,
            "device": self.device.device_id if self.device else None,
            "firmware": self.device.firmware if self.device else None,
            "rtt_ms": None if self.rtt_ms is None else round(self.rtt_ms, 1),
            "owner": self.last_state.get("owner"),
            "head": f"yaw {head.get('yaw_deg')} pitch {head.get('pitch_deg')}" if head else None,
            "torque": self.last_state.get("torque"),
            "selftest": self.last_state.get("selftest"),
            "radar": radar_diag.get("status"),
            "radar_hz": radar_diag.get("frame_rate_hz"),
            "targets": self.radar.latest.targets if self.radar.latest and not self.radar.is_stale else 0,
            "active": None if active is None else f"#{active.id} x={active.x_mm} y={active.y_mm} mm",
        }
