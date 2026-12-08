"""Cards the Pi draws for the body (T3): the weather card, the store, the /card route."""

from __future__ import annotations

import asyncio
from typing import Any

import pytest
from websockets.datastructures import Headers
from websockets.http11 import Request

from companion.cards.show import CardShow
from companion.cards.store import CardStore
from companion.cards.weather import kind, render, rgb565
from companion.config import StackChanConfig
from companion.llm.weather import Weather
from companion.stackchan.protocol import MsgType, Role, image_card_fields
from companion.stackchan.websocket import DeviceServer
from test_tools import fake_fetch

FORECAST = {
    "place": "Springfield, Illinois, United States",
    "now": {"temperature_c": 4.3, "feels_like_c": 1.2, "sky": "partly cloudy", "code": 2, "is_day": True,
            "wind_kmh": 9.7},
    "next_hours": [{"time": f"{h:02d}:00", "temperature_c": 5.0, "rain_chance_pct": 20, "code": 61}
                   for h in range(14, 22)],
    "days": [{"date": "2026-12-02", "code": 61, "min_c": -1.3, "max_c": 4.5, "rain_chance_pct": 58},
             {"date": "2026-12-03", "code": 3, "min_c": 1.6, "max_c": 6.9, "rain_chance_pct": 0}],
}  # fmt: skip


@pytest.mark.parametrize(
    ("w", "h", "lang"), [(377, 532, "en"), (568, 351, "de"), (992, 532, "en"), (120, 90, "en")]
)
def test_weather_card_draws_at_any_size(w: int, h: int, lang: str) -> None:
    img = render(FORECAST, w, h, lang)
    assert img.size == (w, h)
    assert len(rgb565(img)) == w * h * 2


def test_rgb565_packing() -> None:
    from PIL import Image

    img = Image.new("RGB", (2, 1))
    img.putpixel((0, 0), (255, 0, 0))
    img.putpixel((1, 0), (0, 0, 255))
    assert rgb565(img) == bytes([0x00, 0xF8, 0x1F, 0x00])  # red 0xF800, blue 0x001F, little-endian


def test_icon_kinds() -> None:
    assert [kind(c) for c in (0, 2, 3, 45, 61, 80, 73, 95, None)] == [
        "clear", "partly", "cloudy", "fog", "rain", "rain", "snow", "storm", "cloudy"
    ]  # fmt: skip


def test_store_paths_sizes_and_expiry() -> None:
    store = CardStore()
    path = store.add(lambda w, h: render(FORECAST, w, h))
    assert path.startswith("/card/")
    px = store.pixels(path, 100, 80)
    assert px is not None and len(px) == 100 * 80 * 2
    assert store.pixels(path, 100, 80) is px  # cached
    assert store.pixels(path, 0, 80) is None and store.pixels(path, 2000, 80) is None
    assert store.pixels("/card/unknown-token", 100, 80) is None
    assert store.pixels("/etc/passwd", 100, 80) is None
    image_card_fields(path, "weather", 45, title="Weather")  # a valid path for the protocol


def test_device_server_serves_cards() -> None:
    server = DeviceServer(StackChanConfig(), {}, None)  # type: ignore[arg-type]
    store = CardStore()
    server.cards = store
    path = store.add(lambda w, h: render(FORECAST, w, h))

    def get(p: str) -> Any:
        return asyncio.run(server._process_request(None, Request(p, Headers())))  # type: ignore[arg-type]

    ok = get(f"{path}?w=64&h=48")
    assert ok.status_code == 200 and len(ok.body) == 64 * 48 * 2
    assert get(f"{path}?w=64").status_code == 404
    assert get("/card/nothing-here?w=10&h=10").status_code == 404
    assert get("/stackchan") is None  # the WebSocket handshake goes on


def test_card_show_sends_an_image_card() -> None:
    sent: list[dict[str, Any]] = []

    class Server:
        def session(self, role: Role) -> object:
            return object()

        async def request(self, kind: MsgType, to: Role, **fields: Any) -> dict[str, Any]:
            sent.append({"type": kind, **fields})
            return {"ok": True}

    store = CardStore()
    weather = Weather(here=lambda: "Springfield", fetch=fake_fetch([]))
    show = CardShow(Server(), store, weather)
    assert asyncio.run(show.weather("de")).startswith("weather card shown")
    card = sent[0]
    assert card["type"] == MsgType.DISPLAY_SHOW and card["card"] == "image" and card["id"] == "weather"
    assert card["title"] == "Weather: Springfield" and card["full"] is False
    assert store.pixels(card["path"], 50, 50) is not None
    assert card["ttl_s"] == 0  # until a tap or "thanks"


def test_thanks_closes_the_weather_card_only() -> None:
    from types import SimpleNamespace

    from companion.audio.commands import CommandContext, match_command, run_command

    sent: list[dict[str, Any]] = []
    body = SimpleNamespace(last_body_state={"card_id": "weather"})

    class Server:
        def __init__(self) -> None:
            self.body = body

        def session(self, role: Role) -> object:
            return object()

        async def request(self, kind: MsgType, to: Role, **fields: Any) -> dict[str, Any]:
            sent.append({"type": kind, **fields})
            return {"ok": True}

    show = CardShow(Server(), CardStore(), Weather(fetch=fake_fetch([])))
    ctx = CommandContext(dismiss_card=show.dismiss)
    for text, lang, said in (
        ("Thank you!", "en", "You're welcome."),
        ("Danke schön", "de", "Gern geschehen."),
    ):
        body.last_body_state = {"card_id": "weather"}
        m = match_command(text)
        assert m and m.intent == "thanks"
        assert asyncio.run(run_command(m, lang, ctx)) == said
    assert sent[-1] == {"type": MsgType.DISPLAY_CLEAR, "id": "weather"}
    body.last_body_state = {"card_id": "radar-cal"}  # another card, or none: ordinary talk
    m = match_command("thanks")
    assert m and asyncio.run(run_command(m, "en", ctx)) is None
    body.last_body_state = {}
    assert asyncio.run(run_command(m, "en", ctx)) is None


@pytest.mark.parametrize(("w", "h", "lang"), [(377, 532, "de"), (568, 351, "en"), (992, 532, "en")])
def test_clock_card_draws(w: int, h: int, lang: str) -> None:
    import time

    from companion.cards import clock

    now = time.localtime(time.mktime((2026, 2, 28, 9, 5, 0, 0, 0, -1)))
    assert clock.render(now, w, h, lang).size == (w, h)
    assert clock.spoken(now, "en") == "It's 9:05 a.m. Today is Saturday, February 28."
    assert clock.spoken(now, "de") == "Es ist 9 Uhr 5. Heute ist Samstag, der 28. Februar."


def test_time_command_shows_the_clock() -> None:
    from companion.audio.commands import CommandContext, match_command, run_command

    shown: list[str] = []

    async def show_clock(lang: str) -> None:
        shown.append(lang)

    ctx = CommandContext(show_clock=show_clock)
    m = match_command("Wie spät ist es?")
    assert m and m.intent == "time"
    said = asyncio.run(run_command(m, "de", ctx))
    assert said and said.startswith("Es ist") and shown == ["de"]
    assert match_command("what time is it in Tokyo") is None  # a question for Claude
    m = match_command("Dunke")
    assert m and m.intent == "thanks"  # how Whisper heard "danke"


def test_weather_is_kept_for_the_set_time(tmp_path) -> None:  # type: ignore[no-untyped-def]
    log: list[Any] = []
    w = Weather(here=lambda: "Springfield", fetch=fake_fetch(log), settings_path=tmp_path / "weather.json")
    assert w.keep_min == 60  # an hour since 2026-12-08 (was 30)
    asyncio.run(w.run({}))
    asyncio.run(w.run({}))
    assert len(log) == 3  # the place, the forecast, the air: the second question used the kept one
    assert w.set_keep(0).startswith("refused")
    assert w.set_keep(45) == "the weather is kept for 45 minutes"
    assert Weather(settings_path=tmp_path / "weather.json").keep_min == 45


def test_faces_a_quarter_slimmer_except_the_white_robot(tmp_path) -> None:  # type: ignore[no-untyped-def]
    from companion.looks_memory import LooksMemory

    looks = LooksMemory(tmp_path / "looks.json")
    for figure in ("neutral", "feminine", "masculine", "robot"):
        assert looks.sizes(figure) == {"face_width": 75}
    assert looks.sizes("modern") == {}
    looks.remember("feminine", "face_width", 82)  # a size set on the panel wins
    assert LooksMemory(tmp_path / "looks.json").sizes("feminine")["face_width"] == 82
