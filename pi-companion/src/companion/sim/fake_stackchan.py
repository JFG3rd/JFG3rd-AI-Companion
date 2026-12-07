"""Simulated StackChan: speaks protocol v1 exactly like the firmware does.

Use it to develop and test the Pi side without hardware:

    python tools/fake_stackchan.py                          # connect to ws://127.0.0.1:8765/stackchan
    python tools/fake_stackchan.py --url ws://pi.local:8765/stackchan --scenario walk
    python tools/fake_stackchan.py --duration 5 --check     # exit 1 unless handshake + telemetry worked

Behaviour mirrors stackchan-firmware/src/App.cpp: hello on connect (without a
role, like the firmware, so the Pi treats it as the head), presence at 5 Hz
(occupied) / 1 Hz (empty), state + diag at 1 Hz, a link ping every 2 s, acks for
commands that carry a request_id, unknown types ignored.
"""

from __future__ import annotations

import argparse
import asyncio
import logging
import math
import time
from dataclasses import replace
from typing import Any

from companion.radar.calibration import RadarCal
from companion.sim.fake_device import FakeDevice
from companion.stackchan.protocol import PROTOCOL_MAX, PROTOCOL_MIN, MsgType

log = logging.getLogger("fake_stackchan")

SCENARIOS = ("walk", "static", "empty", "person")
SELFTEST_DURATION_S = 9.0


class FakeStackChan(FakeDevice):
    def __init__(
        self,
        url: str,
        device_id: str = "stackchan-sim",
        scenario: str = "walk",
        presence_hz: tuple[float, float] = (5.0, 1.0),
        telemetry_hz: float = 1.0,
        ping_interval_s: float = 2.0,
        proto_range: tuple[int, int] = (PROTOCOL_MIN, PROTOCOL_MAX),
    ) -> None:
        if scenario not in SCENARIOS:
            raise ValueError(f"scenario must be one of {SCENARIOS}")
        super().__init__(url, device_id, ping_interval_s, proto_range)
        self.scenario = scenario
        self.presence_hz = presence_hz
        self.telemetry_hz = telemetry_hz

        self.owner = "AUTO_TRACK"
        self.head = (0.0, 10.0)
        self.head_commanded = False
        self.gaze = (0.0, 0.0)
        self.emotion: str | None = None
        self._selftest_until: float | None = None
        self._owner_before_test = "AUTO_TRACK"
        self._t0 = time.monotonic()
        # Radar calibration: how the simulated radar is really mounted, the calibration the
        # "head" stored (radar_cal), and for scenario "person" where the one person stands
        # (body coordinates, settable by tests).
        self.mounting = RadarCal()
        self.radar_cal: RadarCal | None = None
        self.person: tuple[int, int] | None = (0, 1500)
        self.track_enabled = False
        self.still = False  # hold still (2026-12-07)
        self.last_face: dict[str, int] = {}  # the face's width/height as last set (face_style)
        self.face_rise_mm = 350

    # ------------------------------------------------------------------ public
    @property
    def selftest_active(self) -> bool:
        if self._selftest_until is not None and time.monotonic() >= self._selftest_until:
            self._selftest_until = None
            self.owner = self._owner_before_test
        return self._selftest_until is not None

    def targets(self, t: float | None = None) -> list[dict[str, int]]:
        t = time.monotonic() - self._t0 if t is None else t
        if self.scenario == "empty":
            return []
        if self.scenario == "person":
            if self.person is None:
                return []
            # A real person is never perfectly still: a few mm of jitter (the calibration
            # treats a target that never moves a millimetre as a ghost).
            jx, jy = round(2 * math.sin(7.3 * t)), round(2 * math.cos(5.1 * t))
            x, y = self.person[0] + jx, self.person[1] + jy
            return [{"id": 0, "x_mm": x, "y_mm": y, "speed_cm_s": 0, "res_mm": 360}]
        if self.scenario == "static":
            return [{"id": 0, "x_mm": -420, "y_mm": 1830, "speed_cm_s": 0, "res_mm": 360}]
        people = [
            {
                "id": 0,
                "x_mm": int(900 * math.sin(0.5 * t)),
                "y_mm": int(1600 + 300 * math.sin(0.23 * t)),
                "speed_cm_s": int(45 * math.cos(0.5 * t)),
                "res_mm": 360,
            }
        ]
        if math.sin(0.1 * t) > 0.3:
            people.append({"id": 1, "x_mm": -1200, "y_mm": 2600, "speed_cm_s": 0, "res_mm": 360})
        return people

    # ------------------------------------------------------------------ FakeDevice hooks
    def hello_fields(self) -> dict[str, Any]:
        # No "role": the StackChan firmware predates roles; the Pi treats it as the head.
        return {
            "device_id": self.device_id,
            "caps": ["radar_ld2450", "head_scs0009", "status_view", "radar_cal", "attention", "sim"],
        }

    async def _on_session(self) -> None:
        await self._send_state()
        await self._send_diag(None)

    async def _telemetry_loop(self) -> None:
        last_presence = last_telemetry = last_ping = 0.0
        ping_counter = 0
        while True:
            occupied_hz, empty_hz = self.presence_hz  # read each pass: tests change the rate
            tick = 1.0 / max(occupied_hz, empty_hz, self.telemetry_hz)
            now = time.monotonic()
            people = self.targets()
            presence_period = 1.0 / (occupied_hz if people else empty_hz)
            if not self.session.is_set():
                await asyncio.sleep(tick)
                continue
            if now - last_presence >= presence_period:
                last_presence = now
                await self._send_presence(people)
            if now - last_telemetry >= 1.0 / self.telemetry_hz:
                last_telemetry = now
                await self._send_state()
                await self._send_diag(None, len(people))
            if now - last_ping >= self.ping_interval_s:
                last_ping = now
                ping_counter += 1
                await self._send(MsgType.PING, request_id=f"sc-{ping_counter}")
            await asyncio.sleep(tick)

    async def _handle_command(self, msg: dict[str, Any]) -> None:
        match msg["type"]:
            case MsgType.LOOK:
                if not all(isinstance(msg.get(k), (int, float)) for k in ("x", "y")):
                    await self._ack(msg, False, "invalid_fields")
                    return
                self.owner = "MANUAL_GAZE"
                self.gaze = (float(msg["x"]), float(msg["y"]))
                self.head = (self.gaze[0] * 60.0, 10.0 + self.gaze[1] * 20.0)
                self.head_commanded = True
                log.info("look %s -> MANUAL_GAZE", self.gaze)
                await self._ack(msg, True)
            case MsgType.HEAD:
                if not all(isinstance(msg.get(k), (int, float)) for k in ("yaw_deg", "pitch_deg")):
                    await self._ack(msg, False, "invalid_fields")
                    return
                self.owner = "MANUAL_HEAD"
                self.head = (float(msg["yaw_deg"]), float(msg["pitch_deg"]))
                self.head_commanded = True
                log.info("head %s -> MANUAL_HEAD", self.head)
                await self._ack(msg, True)
            case MsgType.AUTO:
                self.owner = "AUTO_TRACK"
                self._selftest_until = None
                log.info("-> AUTO_TRACK")
                await self._ack(msg, True)
            case MsgType.SELFTEST:
                if self.selftest_active:
                    await self._ack(msg, False, "busy_or_suspended")
                    return
                self._owner_before_test = self.owner
                self._selftest_until = time.monotonic() + SELFTEST_DURATION_S
                log.info("selftest started")
                await self._ack(msg, True)
            case MsgType.GET_DIAG:
                await self._send_diag(msg.get("request_id"))
            case MsgType.RADAR_CAL:
                await self._radar_cal(msg)
            case MsgType.FACE_STYLE:
                if msg.get("reset"):
                    self.last_face = {"width": 95, "height": 95}
                if isinstance(msg.get("size"), int):
                    self.last_face = {"width": msg["size"], "height": msg["size"]}
                for key in ("width", "height"):
                    if isinstance(msg.get(key), int):
                        self.last_face[key] = msg[key]
                await self._ack(msg, True)
            case MsgType.STILL:
                if not isinstance(msg.get("on"), bool):
                    await self._ack(msg, False, "invalid_fields")
                    return
                self.still = msg["on"]
                await self._ack(msg, True)
                await self._send_state()
            case MsgType.TRACK:
                if isinstance(msg.get("enabled"), bool):
                    self.track_enabled = msg["enabled"]
                if isinstance(msg.get("face_rise_mm"), int):
                    self.face_rise_mm = msg["face_rise_mm"]
                await self._ack(msg, True)
                await self._send_state()
            case MsgType.EMOTION:
                # The real firmware ignores emotion until the procedural face (M3); the simulator
                # records it so multi-device broadcasts can be tested.
                self.emotion = msg.get("name")
                await self._ack(msg, False, "unsupported")
            case _:
                await super()._handle_command(msg)

    # ------------------------------------------------------------------ telemetry
    def _attention(self) -> dict[str, Any]:
        """The simulated attention: the nearest person, no filtering."""
        people = self.targets()
        a: dict[str, Any] = {
            "enabled": self.track_enabled,
            "state": "following" if people else "no_target",
            "tracks": len(people),
            "ghosts": 0,
            "face_rise_mm": self.face_rise_mm,
        }
        if people:
            p = min(people, key=lambda q: math.hypot(q["x_mm"], q["y_mm"]))
            dist = math.hypot(p["x_mm"], p["y_mm"]) or 1.0
            a.update(
                track=p["id"] + 1,
                x_mm=p["x_mm"],
                y_mm=p["y_mm"],
                vx_mm_s=0,
                vy_mm_s=0,
                yaw_deg=round(math.degrees(math.atan2(p["x_mm"], p["y_mm"])), 1),
                pitch_deg=round(math.degrees(math.atan2(self.face_rise_mm, dist)), 1),
            )
        return a

    async def _radar_cal(self, msg: dict[str, Any]) -> None:
        keys = ("x_sign", "aim_deg", "offset_x_mm", "offset_y_mm", "height_mm")
        base = RadarCal() if msg.get("reset") or self.radar_cal is None else self.radar_cal
        changes = {k: msg[k] for k in keys if k in msg}
        self.radar_cal = replace(base, **changes) if changes else (None if msg.get("reset") else base)
        await self._ack(msg, True)
        await self._send_state()

    async def _send_presence(self, people: list[dict[str, int]]) -> None:
        # `people` stand in body coordinates; the radar sees them through its mounting, and the
        # head reports them through its stored calibration (identity until one is saved).
        cal = self.radar_cal or RadarCal()
        seen = []
        for p in people:
            rx, ry = self.mounting.sensor_of(p["x_mm"], p["y_mm"])
            bx, by = cal.apply(rx, ry)
            seen.append({**p, "x_mm": round(bx), "y_mm": round(by), "rx_mm": round(rx), "ry_mm": round(ry)})
        people = seen
        active = min(people, key=lambda p: math.hypot(p["x_mm"], p["y_mm"])) if people else None
        fields: dict[str, Any] = {
            "targets": len(people),
            "active_target": active["id"] if active else -1,
            "provisional": True,
            "calibrated": self.radar_cal is not None,
            "list": people,
        }
        if active:
            fields.update(x_mm=active["x_mm"], y_mm=active["y_mm"], speed_cm_s=active["speed_cm_s"])
        await self._send(MsgType.PRESENCE, **fields)

    async def _send_state(self) -> None:
        await self._send(
            MsgType.STATE,
            tracking=False,
            speaking=False,
            owner="CALIBRATION" if self.selftest_active else self.owner,
            selftest=self.selftest_active,
            ota=False,
            torque=self.head_commanded,
            head={"yaw_deg": round(self.head[0], 1), "pitch_deg": round(self.head[1], 1)},
            wifi_rssi=-55,
            uptime_ms=self._enc.now_ms(),
            free_heap=180000,
            radar_cal={"calibrated": self.radar_cal is not None, **(self.radar_cal or RadarCal()).fields()},
            attention=self._attention(),
            still=self.still,
        )

    async def _send_diag(self, request_id: str | None, target_count: int | None = None) -> None:
        elapsed = time.monotonic() - self._t0
        frames = int(elapsed * 10)
        await self._send(
            MsgType.DIAG,
            request_id=request_id,
            radar={
                "status": "OK",
                "bytes_received": frames * 30,
                "valid_frames": frames,
                "invalid_frames": 0,
                "resync_count": 0,
                "last_frame_age_ms": 40,
                "frame_rate_hz": 10.0,
                "detected_target_count": len(self.targets()) if target_count is None else target_count,
            },
            link={"ws_connects": 1, "rtt_ms": self.rtt_ms, "tx_dropped": 0, "rx_dropped": 0},
        )


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Simulated StackChan (protocol v1)")
    parser.add_argument("--url", default="ws://127.0.0.1:8765/stackchan")
    parser.add_argument("--scenario", choices=SCENARIOS, default="walk")
    parser.add_argument("--duration", type=float, default=None, help="seconds to run (default: until closed)")
    parser.add_argument(
        "--check", action="store_true", help="exit 1 unless handshake and telemetry succeeded"
    )
    args = parser.parse_args(argv)
    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(name)s: %(message)s", datefmt="%H:%M:%S")

    fake = FakeStackChan(args.url, scenario=args.scenario)
    try:
        asyncio.run(fake.run(args.duration))
    except KeyboardInterrupt:
        pass
    except OSError as exc:
        log.error("cannot connect to %s: %s", args.url, exc)
        return 1

    ok = bool(fake.hello_ack and fake.hello_ack.get("accepted")) and fake.sent_counts.get("presence", 0) > 0
    log.info("handshake=%s sent=%s rtt_ms=%s", bool(fake.hello_ack), fake.sent_counts, fake.rtt_ms)
    if args.check and not ok:
        log.error("check failed")
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
