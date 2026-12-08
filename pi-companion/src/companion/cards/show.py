"""Putting the Pi's cards on the body (T3): the weather card after a weather answer, or on request."""

from __future__ import annotations

import asyncio
import contextlib
import logging
import time
from typing import Any

from companion.cards import clock as clock_card
from companion.cards import warning as warning_card
from companion.cards.store import CardStore
from companion.cards.weather import render
from companion.stackchan.protocol import MsgType, Role, image_card_fields
from companion.stackchan.websocket import NotConnectedError

log = logging.getLogger(__name__)

WEATHER_CARD_ID = "weather"
WEATHER_TTL_S = 0  # until a tap on it or "thanks" (user, 2026-12-02)
CLOCK_CARD_ID = "time"
WARNING_CARD_ID = "warning"
DISMISSABLE = {WEATHER_CARD_ID, CLOCK_CARD_ID, WARNING_CARD_ID}  # "thanks" (or a tap) closes them


class CardShow:
    def __init__(self, server: Any, store: CardStore, weather: Any) -> None:
        self._server = server
        self._store = store
        self._weather = weather
        self.alerts: Any = None  # WeatherAlerts (weather_alerts.py): warnings on the weather card
        self._clock: tuple[str, bool, int] | None = None  # (lang, full, minute) of the clock card shown

    async def weather(
        self, lang: str = "en", place: str | None = None, ttl_s: int = WEATHER_TTL_S, full: bool = False
    ) -> str:
        """The weather card: the last forecast Claude got, or a fresh one for `place`."""
        if self._server.session(Role.BODY) is None:
            return "the body is not connected"
        forecast = self._weather.last if place is None else None
        if forecast is None:
            text, error = await self._weather.run({"place": place} if place else {})
            if error:
                return text
            forecast = self._weather.last
        if self.alerts is not None and place is None:
            forecast = {**forecast, "warnings": self.alerts.active()}
        path = self._store.add(lambda w, h: render(forecast, w, h, lang))
        title = f"Weather: {str(forecast.get('place', '')).split(',')[0]}"[:48]
        fields = image_card_fields(path, WEATHER_CARD_ID, ttl_s, title=title, full=full)
        try:
            reply = await self._server.request(MsgType.DISPLAY_SHOW, to=Role.BODY, **fields)
        except (NotConnectedError, TimeoutError) as exc:
            return f"no weather card: {exc}"
        if not reply.get("ok"):
            return f"the body refused the card: {reply.get('error')}"
        return f"weather card shown for {forecast.get('place')}"

    async def warning(self, alert: dict[str, Any], lang: str = "en", full: bool = False) -> str:
        """An official weather warning, in red, until a tap or "thanks"."""
        if self._server.session(Role.BODY) is None:
            return "the body is not connected"
        path = self._store.add(lambda w, h: warning_card.render(alert, w, h, lang))
        title = (alert.get("event_de") if lang == "de" else str(alert.get("event", "")).capitalize())[:48]
        fields = image_card_fields(path, WARNING_CARD_ID, 0, title=title, full=full)
        try:
            reply = await self._server.request(MsgType.DISPLAY_SHOW, to=Role.BODY, **fields)
        except (NotConnectedError, TimeoutError) as exc:
            return f"no warning card: {exc}"
        if not reply.get("ok"):
            return f"the body refused the card: {reply.get('error')}"
        return f"warning card shown: {alert.get('event')}"

    async def clock(self, lang: str = "en", full: bool = False) -> str:
        """The clock card: the time, the date and this month's calendar; redrawn each minute while up."""
        if self._server.session(Role.BODY) is None:
            return "the body is not connected"
        now = time.localtime()
        path = self._store.add(lambda w, h: clock_card.render(now, w, h, lang))
        fields = image_card_fields(
            path, CLOCK_CARD_ID, 0, title=f"{now.tm_hour:02d}:{now.tm_min:02d}", full=full
        )
        try:
            reply = await self._server.request(MsgType.DISPLAY_SHOW, to=Role.BODY, **fields)
        except (NotConnectedError, TimeoutError) as exc:
            return f"no clock card: {exc}"
        if not reply.get("ok"):
            return f"the body refused the card: {reply.get('error')}"
        self._clock = (lang, full, now.tm_hour * 60 + now.tm_min)
        return "clock card shown"

    async def keep_clock_fresh(self, poll_s: float = 2.0) -> None:
        """While the clock card is up, a new one each minute (the body swaps it without a gap)."""
        while True:
            await asyncio.sleep(poll_s)
            if self._clock is None:
                continue
            if self._server.body.last_body_state.get("card_id") != CLOCK_CARD_ID:
                self._clock = None  # closed (or replaced)
                continue
            now = time.localtime()
            lang, full, minute = self._clock
            if now.tm_hour * 60 + now.tm_min != minute:
                with contextlib.suppress(Exception):
                    await self.clock(lang, full)

    def expect(self) -> str | None:
        """While a card waits for "thanks": the words to listen for (Whisper hotwords)."""
        shown = self._server.body.last_body_state.get("card_id")
        return "Thanks. Thank you. Danke. Close." if shown in DISMISSABLE else None

    async def dismiss(self) -> bool:
        """ "Thanks": close a card the Pi drew if one is up. False if none is (then it is ordinary talk)."""
        shown = self._server.body.last_body_state.get("card_id")
        if shown not in DISMISSABLE or self._server.session(Role.BODY) is None:
            return False
        with contextlib.suppress(NotConnectedError, TimeoutError):
            await self._server.request(MsgType.DISPLAY_CLEAR, to=Role.BODY, id=shown)
        log.info("card '%s' closed by voice", shown)
        return True

    def weather_soon(self, lang: str) -> None:
        """After a weather answer: the card, without holding up the speech."""

        async def go() -> None:
            with contextlib.suppress(Exception):
                log.info("%s", await self.weather(lang))

        asyncio.get_running_loop().create_task(go())
