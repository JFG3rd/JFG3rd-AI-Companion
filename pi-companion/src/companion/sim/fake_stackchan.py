"""Simulated StackChan: speaks protocol v1 exactly like the firmware does.

Use it to develop and test the Pi side without hardware:

    python tools/fake_stackchan.py                          # connect to ws://127.0.0.1:8765/stackchan
    python tools/fake_stackchan.py --url ws://pi.local:8765/stackchan --scenario walk
    python tools/fake_stackchan.py --duration 5 --check     # exit 1 unless handshake + telemetry worked

Behaviour mirrors stackchan-firmware/src/App.cpp: hello on connect, presence at
5 Hz (occupied) / 1 Hz (empty), state + diag at 1 Hz, a link ping every 2 s,
acks for commands that carry a request_id, unknown types ignored.
"""

from __future__ import annotations

import argparse
import asyncio
import contextlib
import logging
import math
import time
from typing import Any

from websockets.asyncio.client import ClientConnection, connect
from websockets.exceptions import ConnectionClosed

from companion.stackchan.protocol import PROTOCOL_MAX, PROTOCOL_MIN, Encoder, MsgType, ProtocolError, decode

log = logging.getLogger("fake_stackchan")

SCENARIOS = ("walk", "static", "empty")
SELFTEST_DURATION_S = 9.0


class FakeStackChan:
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
        self.url = url
        self.device_id = device_id
        self.scenario = scenario
        self.presence_hz = presence_hz
        self.telemetry_hz = telemetry_hz
        self.ping_interval_s = ping_interval_s
        self.proto_range = proto_range

        self.owner = "AUTO_TRACK"
        self.head = (0.0, 10.0)
        self.head_commanded = False
        self.gaze = (0.0, 0.0)
        self._selftest_until: float | None = None
        self._owner_before_test = "AUTO_TRACK"

        self.session = asyncio.Event()
        self.hello_ack: dict[str, Any] | None = None
        self.received: list[dict[str, Any]] = []
        self.sent_counts: dict[str, int] = {}
        self.rtt_ms: float | None = None
        self._enc = Encoder()
        self._t0 = time.monotonic()
        self._ws: ClientConnection | None = None

    # ------------------------------------------------------------------ public
    async def run(self, duration: float | None = None) -> None:
        async with connect(self.url) as ws:
            self._ws = ws
            await self._send(
                MsgType.HELLO,
                device_id=self.device_id,
                fw="0.1.0-sim",
                proto_min=self.proto_range[0],
                proto_max=self.proto_range[1],
                caps=["radar_ld2450", "head_scs0009", "status_view", "sim"],
            )
            receiver = asyncio.create_task(self._receive_loop(ws))
            telemetry = asyncio.create_task(self._telemetry_loop())
            try:
                if duration is None:
                    await receiver
                else:
                    await asyncio.wait({receiver}, timeout=duration)
            finally:
                for task in (receiver, telemetry):
                    task.cancel()
                    with contextlib.suppress(asyncio.CancelledError, ConnectionClosed):
                        await task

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

    # ------------------------------------------------------------------ internals
    async def _send(self, msg_type: str, **fields: Any) -> None:
        assert self._ws is not None
        await self._ws.send(self._enc.encode(msg_type, **fields))
        self.sent_counts[str(msg_type)] = self.sent_counts.get(str(msg_type), 0) + 1

    async def _ack(self, msg: dict[str, Any], ok: bool, error: str | None = None) -> None:
        if isinstance(msg.get("request_id"), str):
            await self._send(
                MsgType.ACK,
                request_id=msg["request_id"],
                ok=ok,
                error=None if ok else error,
                **{"for": msg["type"]},
            )

    async def _telemetry_loop(self) -> None:
        occupied_hz, empty_hz = self.presence_hz
        tick = 1.0 / max(occupied_hz, empty_hz, self.telemetry_hz)
        last_presence = last_telemetry = last_ping = 0.0
        ping_counter = 0
        while True:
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

    async def _send_presence(self, people: list[dict[str, int]]) -> None:
        active = min(people, key=lambda p: math.hypot(p["x_mm"], p["y_mm"])) if people else None
        fields: dict[str, Any] = {
            "targets": len(people),
            "active_target": active["id"] if active else -1,
            "provisional": True,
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

    async def _receive_loop(self, ws: ClientConnection) -> None:
        try:
            async for raw in ws:
                try:
                    msg = decode(raw)
                except ProtocolError as exc:
                    log.warning("ignoring malformed message: %s", exc)
                    continue
                self.received.append(msg)
                await self._handle(msg)
        except ConnectionClosed as exc:
            # Like the firmware: any close (clean or not) is just "disconnected".
            log.info("connection closed: %s", exc)

    async def _handle(self, msg: dict[str, Any]) -> None:
        match msg["type"]:
            case MsgType.HELLO_ACK:
                self.hello_ack = msg
                if msg.get("accepted"):
                    self.session.set()
                    await self._send_state()
                    await self._send_diag(None)
                log.info("hello_ack accepted=%s proto=%s", msg.get("accepted"), msg.get("proto"))
            case MsgType.PING:
                await self._send(MsgType.PONG, request_id=msg.get("request_id"), echo_t_ms=msg.get("t_ms", 0))
            case MsgType.PONG:
                self.rtt_ms = self._enc.now_ms() - int(msg.get("echo_t_ms", 0))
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
            case _:
                log.info("ignoring unsupported message type %r", msg["type"])
                await self._ack(msg, False, "unsupported")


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
