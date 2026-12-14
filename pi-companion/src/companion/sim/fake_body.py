"""Simulated ESP32-P4 body display: speaks protocol v1 like p4-body-firmware will.

    python tools/fake_body.py                                   # connect to ws://127.0.0.1:8765/stackchan
    python tools/fake_body.py --touch-every 3 --button-every 5  # generate touch / key events
    python tools/fake_body.py --duration 5 --check              # exit 1 unless handshake + telemetry worked

Behaviour: hello with role "body"; body_state after hello_ack and at 1 Hz; a
link ping every 2 s; `emotion` changes the body; `display_show` shows a text
card (ttl expires it) and `display_clear` removes it, both acked; the privacy
key toggles privacy and reports it (`privacy`), the talk key reports clicks
(`button`); touches report gesture and region (`touch`).
"""

from __future__ import annotations

import argparse
import asyncio
import logging
import time
from typing import Any

from companion.sim.fake_device import FakeDevice
from companion.stackchan.protocol import (
    BODY_SHAPE,
    CARD_KINDS,
    EMOTIONS,
    GESTURES,
    PROTOCOL_MAX,
    PROTOCOL_MIN,
    MsgType,
    Role,
)

log = logging.getLogger("fake_body")

TOUCH_REGIONS = ("heart", "torso", "arm_left", "arm_right", "card", "none")
TOUCH_GESTURES = ("tap", "long_press", "swipe_left", "swipe_right")
KEYS = ("talk", "privacy")
KEY_ACTIONS = ("click", "long_press")


class FakeBody(FakeDevice):
    def __init__(
        self,
        url: str,
        device_id: str = "body-sim",
        role: str = Role.BODY.value,
        telemetry_hz: float = 1.0,
        ping_interval_s: float = 2.0,
        proto_range: tuple[int, int] = (PROTOCOL_MIN, PROTOCOL_MAX),
    ) -> None:
        super().__init__(url, device_id, ping_interval_s, proto_range)
        self.role = role
        self.telemetry_hz = telemetry_hz

        self.emotion = "neutral"
        self.gestures: list[str] = []  # gestures played, oldest first
        self.skin: str | None = None  # face_style "face": hands and neck
        self.look: dict[str, str] = {}  # body_style fields received
        self.shape: dict[str, int] = dict.fromkeys(BODY_SHAPE, 100)  # the proportions, in %
        self.intensity = 0.5
        self.card: dict[str, Any] | None = None
        self._card_until: float | None = None
        self.privacy = False
        self.radar_view: dict[str, Any] | None = None
        self.listen_state: dict[str, Any] | None = None
        self.touches = 0

    # ------------------------------------------------------------------ simulated input
    @property
    def screen(self) -> str:
        if self.card is not None and self._card_until is not None and time.monotonic() >= self._card_until:
            log.info("card %s expired", self.card.get("id"))
            self.card = None
            self._card_until = None
        return "card" if self.card is not None else "body"

    async def simulate_touch(self, region: str = "heart", gesture: str = "tap") -> None:
        if region not in TOUCH_REGIONS or gesture not in TOUCH_GESTURES:
            raise ValueError("unknown touch region or gesture")
        self.touches += 1
        await self._send(MsgType.TOUCH, gesture=gesture, region=region, x=512, y=300)

    async def simulate_card_action(self, action: str, card_id: str | None = None) -> None:
        """Tap a button on the shown prompt card (or send any card_action, e.g. from the body menu)."""
        cid = card_id if card_id is not None else (self.card or {}).get("id") or ""
        await self._send(MsgType.CARD_ACTION, card_id=cid, action=action)

    async def simulate_button(self, key: str = "talk", action: str = "click") -> None:
        """Press a keycap. A privacy click toggles privacy locally and reports the new state."""
        if key not in KEYS or action not in KEY_ACTIONS:
            raise ValueError("unknown key or action")
        await self._send(MsgType.BUTTON, key=key, action=action)
        if key == "privacy" and action == "click":
            self.privacy = not self.privacy
            await self._send(MsgType.PRIVACY, on=self.privacy)

    # ------------------------------------------------------------------ FakeDevice hooks
    def hello_fields(self) -> dict[str, Any]:
        return {
            "device_id": self.device_id,
            "role": self.role,
            "caps": ["display_1024x600", "touch_gt911", "keycaps_2", "sim"],
        }

    async def _on_session(self) -> None:
        await self._send_body_state()

    async def _telemetry_loop(self) -> None:
        last_state = last_ping = 0.0
        ping_counter = 0
        while True:
            await asyncio.sleep(0.05)
            if not self.session.is_set():
                continue
            now = time.monotonic()
            if now - last_state >= 1.0 / self.telemetry_hz:
                last_state = now
                await self._send_body_state()
            if now - last_ping >= self.ping_interval_s:
                last_ping = now
                ping_counter += 1
                await self._send(MsgType.PING, request_id=f"body-{ping_counter}")

    async def _handle_command(self, msg: dict[str, Any]) -> None:
        match msg["type"]:
            case MsgType.EMOTION:
                name = msg.get("name")
                if name not in EMOTIONS:
                    await self._ack(msg, False, "invalid_fields")
                    return
                self.emotion = name
                self.intensity = float(msg.get("intensity", 0.7))
                log.info("emotion %s %.2f", self.emotion, self.intensity)
                await self._ack(msg, True)
            case MsgType.FACE_STYLE:
                if "reset" in msg:
                    self.skin = None
                if "face" in msg:
                    self.skin = str(msg["face"])
                await self._ack(msg, True)
            case MsgType.BODY_STYLE:
                self.look = {} if msg.get("reset") else self.look
                self.look.update(
                    {k: msg[k] for k in ("figure", "outfit", "shirt", "top", "bottom", "scale") if k in msg}
                )
                self.shape.update({k: int(msg[k]) for k in BODY_SHAPE if k in msg})  # kept through reset
                await self._ack(msg, True)
            case MsgType.GESTURE:
                if msg.get("name") not in GESTURES:
                    await self._ack(msg, False, "invalid_fields")
                    return
                self.gestures.append(str(msg["name"]))
                log.info("gesture %s", msg["name"])
                await self._ack(msg, True)
            case MsgType.DISPLAY_SHOW:
                if msg.get("card") not in CARD_KINDS:
                    await self._ack(msg, False, "unsupported_card")
                    return
                if not isinstance(msg.get("text"), str):
                    await self._ack(msg, False, "invalid_fields")
                    return
                self.card = {
                    k: msg.get(k) for k in ("card", "id", "title", "text", "ttl_s", "actions", "radar")
                }
                ttl = int(msg.get("ttl_s") or 0)
                self._card_until = time.monotonic() + ttl if ttl > 0 else None
                log.info("card shown: %r", msg["text"][:40])
                await self._ack(msg, True)
            case MsgType.DISPLAY_CLEAR:
                if msg.get("id") is None or (self.card and self.card.get("id") == msg.get("id")):
                    self.card = None
                    self._card_until = None
                await self._ack(msg, True)
            case MsgType.RADAR_VIEW:
                self.radar_view = msg  # marks on the radar card's plot; not acked
            case MsgType.LISTEN_STATE:
                self.listen_state = msg  # for the status bar; not acked
            case _:
                await super()._handle_command(msg)

    async def _send_body_state(self) -> None:
        await self._send(
            MsgType.BODY_STATE,
            screen=self.screen,
            emotion=self.emotion,
            card_id=self.card.get("id") if self.card else None,
            privacy=self.privacy,
            volume=70,
            muted=False,
            fps=60,
            free_heap=250000,
            free_psram=30000000,
            uptime_ms=self._enc.now_ms(),
            net="wifi",
            wifi_rssi=-50,
            ip="127.0.0.1",
            touches=self.touches,
            figure=self.look.get("figure", "neutral"),
            scale=self.look.get("scale", 95),
            **self.shape,
            link={"ws_connects": 1, "rtt_ms": self.rtt_ms, "tx_dropped": 0, "rx_dropped": 0},
        )


async def _event_generator(fake: FakeBody, touch_every: float | None, button_every: float | None) -> None:
    await fake.session.wait()
    last_touch = last_button = time.monotonic()
    while True:
        await asyncio.sleep(0.2)
        now = time.monotonic()
        if touch_every and now - last_touch >= touch_every:
            last_touch = now
            await fake.simulate_touch("heart")
        if button_every and now - last_button >= button_every:
            last_button = now
            await fake.simulate_button("talk")


async def _run(fake: FakeBody, duration: float | None, touch_every: float | None, button_every: float | None):
    events = asyncio.create_task(_event_generator(fake, touch_every, button_every))
    try:
        await fake.run(duration)
    finally:
        events.cancel()


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Simulated ESP32-P4 body display (protocol v1)")
    parser.add_argument("--url", default="ws://127.0.0.1:8765/stackchan")
    parser.add_argument("--device-id", default="body-sim")
    parser.add_argument("--duration", type=float, default=None, help="seconds to run (default: until closed)")
    parser.add_argument("--touch-every", type=float, default=None, help="send a heart tap every N seconds")
    parser.add_argument("--button-every", type=float, default=None, help="click the talk key every N seconds")
    parser.add_argument(
        "--check", action="store_true", help="exit 1 unless handshake and telemetry succeeded"
    )
    args = parser.parse_args(argv)
    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(name)s: %(message)s", datefmt="%H:%M:%S")

    fake = FakeBody(args.url, device_id=args.device_id)
    try:
        asyncio.run(_run(fake, args.duration, args.touch_every, args.button_every))
    except KeyboardInterrupt:
        pass
    except OSError as exc:
        log.error("cannot connect to %s: %s", args.url, exc)
        return 1

    ok = bool(fake.hello_ack and fake.hello_ack.get("accepted")) and fake.sent_counts.get("body_state", 0) > 0
    log.info("handshake=%s sent=%s rtt_ms=%s", bool(fake.hello_ack), fake.sent_counts, fake.rtt_ms)
    if args.check and not ok:
        log.error("check failed")
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
