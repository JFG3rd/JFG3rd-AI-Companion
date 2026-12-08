"""The weather said without Claude, air and pollen, official warnings and the quiet hours (2026-12-08)."""

from __future__ import annotations

import asyncio
import io
import json
import time
import urllib.error
from datetime import datetime
from pathlib import Path
from typing import Any

import pytest

from companion.announce import Announcer, in_window, minutes
from companion.audio.commands import CommandContext, match_command, run_command
from companion.cards import warning as warning_card
from companion.cards.weather import render as weather_render
from companion.llm.weather import AIR_URL, FORECAST_URL, GEO_URL, KEEP_MIN, Weather, spoken_summary
from companion.weather_alerts import ALERTS_URL, WeatherAlerts, normalise

GEO = {"results": [{"name": "Berlin", "admin1": "Berlin", "country": "Germany", "country_code": "DE",
                    "latitude": 52.5, "longitude": 13.4, "timezone": "Europe/Berlin"}]}  # fmt: skip
FORECAST = {
    "current": {"time": "2026-12-08T14:00", "temperature_2m": 4.2, "apparent_temperature": 0.6,
                "weather_code": 3, "wind_speed_10m": 14.0, "precipitation": 0.0, "relative_humidity_2m": 80,
                "is_day": 1},
    "hourly": {"time": ["2026-12-08T15:00"], "temperature_2m": [4.0], "precipitation_probability": [10],
               "weather_code": [3]},
    "daily": {"time": ["2026-12-08", "2026-12-09"], "weather_code": [3, 61], "temperature_2m_min": [1.6, 2.2],
              "temperature_2m_max": [5.4, 7.0], "precipitation_probability_max": [40, 80],
              "sunrise": ["2026-12-08T08:05", "2026-12-09T08:06"],
              "sunset": ["2026-12-08T15:53", "2026-12-09T15:53"]},
}  # fmt: skip
AIR = {"current": {"european_aqi": 33, "pm2_5": 8.0, "alder_pollen": 0.0, "birch_pollen": 140.0,
                   "grass_pollen": 25.0, "mugwort_pollen": 0.0, "ragweed_pollen": 0.0}}  # fmt: skip

NOW = datetime(2026, 12, 8, 14, 0).timestamp()


def alert_raw(aid: str, severity: str, hours: float = 4, starts_in_h: float = 0) -> dict[str, Any]:
    return {
        "alert_id": aid,
        "severity": severity,
        "event_en": "storm gusts" if severity != "minor" else "frost",
        "event_de": "STURMBÖEN" if severity != "minor" else "FROST",
        "headline_en": "Official WARNING",
        "headline_de": "Amtliche WARNUNG",
        "description_en": "Gusts up to 85 km/h.",
        "description_de": "Böen bis 85 km/h.",
        "instruction_en": "Secure loose objects.",
        "instruction_de": "Lose Gegenstände sichern.",
        "onset": datetime.fromtimestamp(NOW + starts_in_h * 3600).astimezone().isoformat(),
        "expires": datetime.fromtimestamp(NOW + hours * 3600).astimezone().isoformat(),
    }


def fetcher(alerts: list[dict[str, Any]] | Exception, log: list[str] | None = None) -> Any:
    def fetch(url: str, params: dict[str, Any]) -> Any:
        if log is not None:
            log.append(url)
        if url == GEO_URL:
            return GEO
        if url == FORECAST_URL:
            return FORECAST
        if url == AIR_URL:
            return AIR
        if url == ALERTS_URL:
            if isinstance(alerts, Exception):
                raise alerts
            return {"alerts": alerts, "location": {"name": "Berl. - Mitte"}}
        raise AssertionError(url)

    return fetch


def test_the_forecast_is_kept_an_hour_and_has_the_air(tmp_path: Path) -> None:
    log: list[str] = []
    w = Weather(here=lambda: "Berlin", fetch=fetcher([], log), settings_path=tmp_path / "w.json")
    assert w.keep_min == KEEP_MIN == 60
    f = w.forecast()
    assert f["air"]["aqi"] == 33 and f["air"]["aqi_level"] == "fair"
    assert f["air"]["pollen_high"] == ["birch"] and f["air"]["pollen_moderate"] == ["grass"]
    w.forecast()
    assert log.count(FORECAST_URL) == 1  # the second is from the cache
    assert w.set_keep(3).startswith("refused") and w.set_keep(360).endswith("360 minutes")
    assert Weather(settings_path=tmp_path / "w.json").keep_min == 360


def test_no_air_still_gives_the_forecast() -> None:
    def fetch(url: str, params: dict[str, Any]) -> Any:
        if url == AIR_URL:
            raise OSError("down")
        return fetcher([])(url, params)

    assert Weather(here=lambda: "Berlin", fetch=fetch).forecast()["air"] is None


def test_the_weather_said_in_english_and_german() -> None:
    w = Weather(here=lambda: "Berlin", fetch=fetcher([])).forecast()
    en = spoken_summary(w, "en")
    assert en.startswith("In Berlin it's 4 degrees and overcast, feels like 1.")
    assert "Today between 2 and 5 degrees, 40 percent chance of rain." in en
    assert "High pollen: birch." in en
    de = spoken_summary(w, "de", day=1)
    assert de == "Morgen zwischen 2 und 7 Grad, leichter Regen, Regenwahrscheinlichkeit 80 Prozent."
    assert spoken_summary(w, "de", air=True) == "Die Luft in Berlin ist ordentlich. Viel Pollen: Birke."
    warned = spoken_summary(
        w, "en", warnings=[{"event": "frost", "span": {"en": "until 05:00"}}, {"event": "icy surfaces"}]
    )
    assert warned.startswith("Weather warning: frost and icy surfaces, until 05:00. In Berlin")


def test_weather_questions_are_answered_without_claude() -> None:
    assert match_command("What's the weather like?").intent == "weather"
    assert match_command("Will it rain tomorrow?").intent == "weather_tomorrow"
    assert match_command("Wie ist die Luftqualität?").intent == "air"
    assert match_command("Should I take an umbrella to Hamburg tomorrow?") is None  # Claude's

    asked: list[tuple[str, str]] = []

    async def weather(kind: str, lang: str) -> str | None:
        asked.append((kind, lang))
        return "Sunny." if kind != "air" else None

    ctx = CommandContext(weather=weather)
    assert asyncio.run(run_command(match_command("wie wird das wetter morgen"), "de", ctx)) == "Sunny."
    assert asyncio.run(run_command(match_command("pollen"), "en", ctx)) is None  # None: Claude takes it
    assert asked == [("tomorrow", "de"), ("air", "en")]
    assert asyncio.run(run_command(match_command("weather"), "en", CommandContext())) is None


def test_a_warning_in_both_languages() -> None:
    a = normalise(alert_raw("a1", "severe", hours=4, starts_in_h=2), "Berl. - Mitte", NOW)
    assert a["event"] == "storm gusts" and a["event_de"] == "Sturmböen"
    assert a["span"] == {"en": "from 16:00 until 18:00", "de": "ab 16 Uhr bis 18 Uhr"}
    assert (
        a["spoken"]["en"]
        == "Official weather warning for Mitte: storm gusts, from 16:00 until 18:00."
    )
    night = normalise(alert_raw("a2", "moderate", hours=14), "B", NOW)
    assert night["span"]["de"] == "bis morgen 4 Uhr"


def make_alerts(tmp_path: Path, alerts: Any, clock: float = NOW) -> WeatherAlerts:
    weather = Weather(here=lambda: "Berlin", fetch=fetcher(alerts))
    return WeatherAlerts(weather, tmp_path / "alerts.json", fetch=fetcher(alerts), clock=lambda: clock)


def test_warnings_from_the_chosen_level_are_said_once(tmp_path: Path) -> None:
    wa = make_alerts(tmp_path, [alert_raw("frost", "minor"), alert_raw("gale", "moderate")])
    wa.check()
    assert [a["id"] for a in wa.active()] == ["gale"]  # moderate and above by default
    assert wa.status_text("de") == "Sturmböen" and wa.status_text("en") == "Storm gusts"
    got: list[str] = []

    async def on_new(alert: dict[str, Any]) -> None:
        got.append(alert["id"])

    asyncio.run(wa.deliver(on_new))
    asyncio.run(wa.deliver(on_new))
    assert got == ["gale"]  # handed on once
    wa.mark_announced(wa.active()[0])
    again = make_alerts(tmp_path, [alert_raw("frost", "minor"), alert_raw("gale", "moderate")])
    again.check()
    assert again.pending() == []  # said before the restart: not again
    assert again.set_level("minor").endswith("minor") and [a["id"] for a in again.pending()] == ["frost"]
    assert again.set_enabled(False) and again.active() == [] and again.status_text() is None


def test_expired_warnings_go(tmp_path: Path) -> None:
    wa = make_alerts(tmp_path, [alert_raw("gale", "severe", hours=1)], clock=NOW + 2 * 3600)
    assert wa.check() == [] and wa.active() == []


def test_outside_germany_there_is_no_warning_service(tmp_path: Path) -> None:
    err = urllib.error.HTTPError(ALERTS_URL, 404, "Not Found", {}, io.BytesIO(b"{}"))  # type: ignore[arg-type]
    wa = make_alerts(tmp_path, err)
    assert wa.check() == [] and "only Germany" in wa.service
    assert "none active" in wa.describe()


def test_a_test_warning(tmp_path: Path) -> None:
    wa = make_alerts(tmp_path, [])
    a = wa.add_test()
    assert a["severity"] == "severe" and wa.active() == [a] and a["spoken"]["de"].startswith("Amtliche")


def test_the_weather_tool_tells_claude_the_warnings(tmp_path: Path) -> None:
    wa = make_alerts(tmp_path, [alert_raw("gale", "severe")])
    wa.check()
    w = Weather(here=lambda: "Berlin", fetch=fetcher([]))
    w.alerts = wa.active
    text, error = asyncio.run(w.run({}))
    data = json.loads(text)
    assert not error and data["official_warnings"][0]["event"] == "storm gusts"
    assert data["air"]["aqi_level"] == "fair"
    text, _ = asyncio.run(w.run({"place": "Berlin"}))
    assert "official_warnings" not in json.loads(text)  # only for where the robot is


def test_the_cards_draw() -> None:
    w = Weather(here=lambda: "Berlin", fetch=fetcher([])).forecast()
    a = normalise(alert_raw("gale", "severe"), "Berl. - Mitte", NOW)
    for width, height in ((377, 532), (568, 351)):
        assert weather_render({**w, "warnings": [a]}, width, height, "de").size == (width, height)
        assert warning_card.render(a, width, height, "en").size == (width, height)


def test_quiet_hours_pass_midnight(tmp_path: Path) -> None:
    assert minutes("07:30") == 450 and in_window(23 * 60, 22 * 60, 7 * 60) and in_window(60, 1320, 420)
    assert not in_window(12 * 60, 1320, 420) and in_window(600, 540, 720) and not in_window(0, 0, 0)
    with pytest.raises(ValueError):
        minutes("25:00")
    said: list[str] = []

    async def say(text: str, lang: str) -> None:
        said.append(text)

    hour = [23]
    a = Announcer(say, settings_path=tmp_path / "a.json", clock=lambda: time.struct_time(
        (2026, 12, 8, hour[0], 0, 0, 0, 342, 0)), poll_s=0.001)  # fmt: skip
    assert a.why_not() == "quiet hours"
    assert a.set_quiet("21:00", "06:30") == "quiet hours 21:00-06:30"
    assert Announcer(say, settings_path=tmp_path / "a.json").quiet == ("21:00", "06:30")
    assert a.set_quiet("9", "x").startswith("refused")

    async def wait_then_morning() -> bool:
        task = asyncio.create_task(a.say_when_possible("Storm."))
        await asyncio.sleep(0.02)
        assert said == []  # still night
        hour[0] = 8
        return await task

    assert asyncio.run(wait_then_morning()) and said == ["Storm."]
    nobody = Announcer(say, present=lambda: False, clock=lambda: time.struct_time(
        (2026, 12, 8, 12, 0, 0, 0, 342, 0)), poll_s=0.001)  # fmt: skip
    assert nobody.why_not() == "nobody near" and nobody.why_not(need_presence=False) is None
    assert not asyncio.run(nobody.say_when_possible("x", until=lambda: True))
