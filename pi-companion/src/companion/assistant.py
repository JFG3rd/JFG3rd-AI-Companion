"""pi-companion entry point.

Milestones 1 and 1.2: runs the WebSocket server for the StackChan head and the
ESP32-P4 body display, collects telemetry, and offers a development console and
a browser control panel (http://<pi>:8080/, see companion/web/).
Speech, Claude and memory are added in later milestones as separate modules
under audio/, llm/ and conversation/.

    companion                   server + interactive console
    companion --no-cli          server only (e.g. under systemd)
    companion --config PATH     alternative config file
"""

from __future__ import annotations

import argparse
import asyncio
import contextlib
import logging
import signal
from pathlib import Path
from typing import Any

from companion import __version__
from companion.announce import Announcer
from companion.archive import Archive
from companion.audio.commands import CommandContext
from companion.audio.hub import AudioHub
from companion.audio.listening import ListenService
from companion.audio.stt import WhisperStt
from companion.audio.tts import PiperTts
from companion.audio.voices import VoiceSettings
from companion.camera import BodyCamera
from companion.camera_live import LiveRelay
from companion.captions import Captions
from companion.cards.show import CardShow
from companion.cards.store import CardStore
from companion.cli import CommandRunner, interactive, parse_command
from companion.config import AppConfig, ConfigError, load_config
from companion.llm.claude import ClaudeChat
from companion.llm.costs import CostBook
from companion.llm.weather import Weather, WeatherError
from companion.looks_memory import LooksMemory
from companion.profile import Profile
from companion.radar.cal_routine import RadarCalRoutine
from companion.radar.target_state import TargetState
from companion.radar.where import describe as radar_where
from companion.schedule import Schedule
from companion.secret_store import SecretStore
from companion.security import Security
from companion.services.latency import LatencyTracker
from companion.services.logging import setup_logging
from companion.stackchan.power import ALERTS as POWER_ALERTS
from companion.stackchan.power import HeadPower
from companion.stackchan.privacy import PrivacyMirror
from companion.stackchan.protocol import MsgType, Role
from companion.stackchan.state import BodyState, StackChanState
from companion.stackchan.wake import WakeOnPoke
from companion.stackchan.websocket import DeviceServer
from companion.status_bar import announce_status
from companion.vision.faces import FaceFinder, make_detector
from companion.vision.fov import FovCalibration
from companion.weather_alerts import WeatherAlerts
from companion.web.server import WebPanel
from companion.workspace import ConversationLog

log = logging.getLogger("companion")


async def _purge_daily(archive: Archive) -> None:
    """Archive entries older than its keep time go, once a day (and at the start)."""
    while True:
        await asyncio.sleep(24 * 3600)
        archive.purge()


async def run(cfg: AppConfig, use_cli: bool = True) -> None:
    latency = LatencyTracker(
        cfg.resolve(cfg.latency.file),
        enabled=cfg.latency.enabled,
        max_bytes=int(cfg.latency.max_mb * 1_000_000),
        backups=cfg.latency.backups,
    )
    states = {
        Role.HEAD: StackChanState(radar=TargetState(stale_after_s=cfg.stackchan.presence_stale_s)),
        Role.BODY: BodyState(),
    }
    secret_store = SecretStore(cfg.resolve("state/secrets.json"))  # one instance: one writer of the file
    # M1.4: the robot's CA, paired devices, the one login of the three pages (TLS where cfg.web.tls).
    security = (
        Security(cfg.resolve("state"), secret_store, cfg.web.password, cfg.web, cfg.stackchan)
        if cfg.web.tls
        else None
    )
    server = DeviceServer(cfg.stackchan, states, latency, security)

    stop = asyncio.Event()
    loop = asyncio.get_running_loop()
    for sig in (signal.SIGINT, signal.SIGTERM):
        with contextlib.suppress(NotImplementedError):
            loop.add_signal_handler(sig, stop.set)

    await server.start()
    radar_cal = RadarCalRoutine(server)
    looks = LooksMemory(cfg.resolve("state/looks.json"))  # face/body sizes per body figure
    server.audio = AudioHub()  # the body's voice link (/audio)
    tts = PiperTts(cfg.resolve("state/voices"), VoiceSettings(cfg.resolve("state/voice.json")))
    preload = asyncio.create_task(tts.preload())  # so the first sentence is not 2 s late
    runner = CommandRunner(
        server,
        latency,
        radar_cal=radar_cal,
        looks=looks,
        tts=tts,
        recordings_dir=cfg.resolve("state/recordings"),
        # base by default; whisper.cpp where installed: ~0.5 s per sentence (faster-whisper ~3 s)
        stt=WhisperStt(cfg.resolve("state/stt")),
    )

    def preload_stt() -> None:
        try:
            runner.stt.preload()
            log.info("speech-to-text ready: %s", runner.stt.describe())
        except Exception as exc:  # listening says why when it is used
            log.warning("speech-to-text not ready: %s", exc)

    stt_preload = asyncio.create_task(asyncio.to_thread(preload_stt))
    radar_cal.say = runner.say  # the calibration's prompts are spoken too: you are away from the screen
    # Listening: tap to talk (the Talk key), the wake phrase, or always; privacy stops it.
    listen = ListenService(
        server,
        runner.stt,
        cfg.resolve("state/listen.json"),
        cfg.resolve("state/wake"),
        say=runner.say,
        stop_speaking=runner.stop_speaking,
    )
    runner.listen = listen
    # Claude (M6): the API key from the panel (state/secrets.json) or ANTHROPIC_API_KEY.
    claude = ClaudeChat(
        secret_store,
        cfg.resolve("state/claude.json"),
        cfg.resolve(cfg.personality_file),
        config_model=cfg.llm.model,
    )
    runner.claude = claude
    listen.brain = claude
    profile = Profile(cfg.resolve("state/profile.json"))  # who it lives with, places, notes (T1)
    claude.profile = profile
    costs = CostBook(cfg.resolve("state/costs.json"))  # what Claude costs, budgets (M6)
    claude.costs = costs
    runner.costs = costs
    weather = Weather(  # the get_weather tool (T2)
        here=lambda: (profile.here() or {}).get("city"), settings_path=cfg.resolve("state/weather.json")
    )
    claude.weather = weather
    runner.weather = weather
    card_store = CardStore()  # cards the Pi draws for the body (T3), fetched from /card/<token>
    server.cards = card_store
    cards = CardShow(server, card_store, weather)
    # Official weather warnings (DWD, 2026-12-08): on the weather card, in every weather answer, said once.
    alerts = WeatherAlerts(weather, cfg.resolve("state/alerts.json"))
    weather.alerts = alerts.active
    cards.alerts = alerts
    runner.alerts = alerts
    # Timers, alarms and reminders (M11 slice 2): by voice, Claude's tools, the panel.
    schedule = Schedule(cfg.resolve("state/schedule.json"))
    claude.schedule = schedule
    runner.schedule = schedule
    runner.cards = cards
    listen.cards = cards
    listen.expect = cards.expect
    listen.say_stream = runner.say_stream  # slice B: Claude's sentences spoken as they come
    listen.express = runner.express  # slice C: the feelings in Claude's answer, on the face and body
    listen.calm_later = runner.calm_later
    archive = Archive(cfg.resolve("state/archive.db"), cfg.resolve("state/archive.json"))  # T4
    runner.archive = archive
    listen.archive = archive
    conversation = ConversationLog()  # the workspace page shows it and adds to it (T5)
    claude.log = conversation
    runner.workspace = conversation

    # What is this? / scan (2026-12-04); its key goes to the body on every body session (2026-12-05).
    camera = BodyCamera(server, cfg.resolve("state/camera.json"), secret_store=secret_store)
    if security is not None:  # only a paired body (TLS) gets the key

        async def send_camera_key(_session: object) -> None:
            await camera.send_key()

        security.hooks[Role.BODY].append(send_camera_key)
    listen.camera = camera
    runner.camera = camera
    # The head's camera (2026-12-06): the same key, sent on every trusted head session; what do you see?
    head_camera = BodyCamera(server, None, secret_store=secret_store, role=Role.HEAD)
    if security is not None:

        async def send_head_camera_key(_session: object) -> None:
            await head_camera.send_key()

        security.hooks[Role.HEAD].append(send_head_camera_key)
    listen.head_camera = head_camera
    runner.head_camera = head_camera
    mirror = PrivacyMirror(server)  # the head follows the body's privacy (its camera, a mark on its face)
    if security is not None:

        async def tell_head_privacy(_session: object) -> None:
            await mirror.tell()

        security.hooks[Role.HEAD].append(tell_head_privacy)
    # Eye contact (M9 slice 2): the head camera's live stream, shared by the panel and the face finder.
    head_relay = LiveRelay(head_camera.live_target, name="head")
    runner.head_relay = head_relay
    detector, no_detector = make_detector(cfg.vision.backend, cfg.resolve(cfg.vision.model), cfg.vision.score)
    if detector is None:
        log.info("eye contact: no face detector (%s)", no_detector)
    faces = FaceFinder(
        server,
        head_relay,
        lambda: not mirror.wanted(),
        detector,
        no_detector,
        cfg.resolve("state/vision.json"),
    )
    runner.faces = faces
    runner.fov = FovCalibration(server, head_relay, detector, lambda: not mirror.wanted())
    looking: set[asyncio.Task[str]] = set()

    def on_card_action(card_id: str, action: str) -> None:
        """Prompts and the menu on the body's touchscreen: the radar calibration, small talk, following
        people, the camera."""
        if card_id == "body-menu" and action in ("small_talk_on", "small_talk_off"):
            log.info("%s (body menu)", claude.set_small_talk(action == "small_talk_on"))
            return
        if card_id == "body-menu" and action in ("follow_on", "follow_off", "still_on", "still_off"):
            line = {
                "follow_on": "track on",
                "follow_off": "track off",
                "still_on": "still on",
                "still_off": "still off",
            }[action]

            async def follow() -> None:
                log.info("%s (body menu): %s", line, await runner.run(parse_command(line)))

            task = asyncio.get_running_loop().create_task(follow())
            looking.add(task)
            task.add_done_callback(looking.discard)
            return
        if card_id == "body-menu" and action in ("camera_what", "camera_scan"):
            log.info("camera: %s (body menu)", action)
            task = asyncio.get_running_loop().create_task(listen.look(action.removeprefix("camera_")))
            looking.add(task)
            task.add_done_callback(looking.discard)
            return
        radar_cal.on_card_action(card_id, action)

    server.on_card_action = on_card_action
    # The weather card as soon as Claude has the forecast (before it starts speaking).
    claude.on_tool = lambda name, lang: cards.weather_soon(lang) if name == "get_weather" else None
    runner.profile = profile
    captions = Captions(server, cfg.resolve("state/display.json"))  # under the body figure
    runner.captions = captions
    listen.captions = captions

    async def run_line(line: str) -> str:
        return await runner.run(parse_command(line))

    async def privacy_on() -> None:
        await server.request(MsgType.PRIVACY, to=Role.BODY, on=True)

    def body_volume() -> int | None:
        v = server.body.last_body_state.get("volume")
        return v if isinstance(v, int) else None

    async def tidy_note(text: str, lang: str) -> tuple[str, str] | None:
        # Only in the claude reply mode does what was heard leave the Pi.
        return await claude.tidy_note(text, lang) if listen.reply == "claude" else None

    # Voice commands (stop, privacy on, follow me, louder...; the radar calibration's answers).
    listen.commands = CommandContext(
        radar_cal=radar_cal,
        stop_speaking=runner.stop_speaking,
        run=run_line,
        privacy_on=privacy_on,
        volume=body_volume,
        profile=profile,
        noted=claude.noted,
        tidy=tidy_note,
        dismiss_card=cards.dismiss,
        show_clock=cards.clock,
        look=listen.look,
        radar_where=lambda lang: radar_where(server.state.radar, lang),
    )
    radar_cal.ask = listen.ask_for_commands  # the calibration listens for start / save / again / cancel
    server.on_button = listen.on_button
    server.on_privacy = listen.on_privacy
    server.on_touch = WakeOnPoke(server).on_touch  # a poke on either screen wakes a sleepy robot
    head_power = HeadPower(cfg.resolve(cfg.logging.dir) / "head_power.csv")  # the head's supply
    server.on_head_state = head_power.on_state
    server.on_head_gone = head_power.on_disconnect
    power_tasks: set[asyncio.Task[Any]] = set()

    def power_alert(kind: str, _reading: dict[str, Any]) -> None:
        # The robot says it once (in the language last heard); the status bar shows "On battery".
        lang = "de" if listen.last_lang == "de" else "en"
        task = asyncio.get_running_loop().create_task(runner.say(POWER_ALERTS[kind][lang], lang))
        power_tasks.add(task)
        task.add_done_callback(power_tasks.discard)

    head_power.on_alert = power_alert
    # Speaking when nobody asked (2026-12-08): when free, someone near and not in the quiet hours.
    announcer = Announcer(
        runner.say,
        busy=lambda: listen.state in ("listening", "thinking") or bool(server.audio and server.audio.playing),
        present=lambda: server.state.radar.occupied,
        settings_path=cfg.resolve("state/announce.json"),
    )
    runner.announcer = announcer
    announcing: set[asyncio.Task[Any]] = set()

    async def new_warning(alert: dict[str, Any]) -> None:
        lang = "de" if listen.last_lang == "de" else "en"
        log.info("%s", await cards.warning(alert, lang))
        more = " Mehr dazu auf meinem Bildschirm." if lang == "de" else " There is more on my screen."

        async def say_it() -> None:
            said = await announcer.say_when_possible(
                alert["spoken"][lang] + more, lang, until=lambda: alert not in alerts.active()
            )
            if said:
                alerts.mark_announced(alert)

        task = asyncio.get_running_loop().create_task(say_it())
        announcing.add(task)
        task.add_done_callback(announcing.discard)

    async def weather_said(kind: str, lang: str) -> str | None:
        """ "What's the weather?" answered on the Pi (no Claude), with the weather card."""
        day = 1 if kind == "tomorrow" else 0
        try:
            text = await asyncio.to_thread(weather.spoken, lang, day, kind == "air")
        except WeatherError as exc:
            log.info("weather by voice: %s (Claude takes it)", exc)
            return None
        except Exception as exc:
            log.warning("weather by voice: %s", exc)
            return (
                "Ich erreiche den Wetterdienst gerade nicht."
                if lang == "de"
                else "I can't reach the weather service right now."
            )
        cards.weather_soon(lang)
        return text

    listen.commands.weather = weather_said

    async def answered() -> None:
        await cards.close_ring()

    def ring(item: dict[str, Any]) -> None:
        """Something is due: the card at once, then a chime and the words (after a conversation that is
        going on, at most 30 s later). Quiet hours do not hold it: it was asked for."""
        lang = item.get("lang", "en")

        async def go() -> None:
            log.info("%s", await cards.ring(item, lang))
            for _ in range(30):
                if listen.state not in ("listening", "thinking") and not (
                    server.audio and server.audio.playing
                ):
                    break
                await asyncio.sleep(1)
            if item.get("ringing"):  # not answered meanwhile
                await runner.ring(schedule.ring_text(item, lang), lang)

        task = asyncio.get_running_loop().create_task(go())
        announcing.add(task)
        task.add_done_callback(announcing.discard)

    async def ring_now(item: dict[str, Any]) -> None:
        ring(item)

    async def watch_ring() -> None:
        """A tap on the ringing card answers it."""
        while True:
            await asyncio.sleep(1)
            if schedule.ringing() and cards.ring_closed():
                for item in schedule.done():
                    log.info("schedule: answered by a tap: %s %s", item["kind"], item.get("text", ""))

    listen.commands.schedule = schedule
    listen.commands.answered = answered
    listen.commands.show_reminders = lambda lang: cards.reminders(schedule, lang)
    runner.on_answered = answered
    runner.on_new_warning = new_warning
    listen.start()
    status_task = asyncio.create_task(  # status bar
        announce_status(
            server,
            costs,
            power=head_power,
            warning=lambda: alerts.status_text(listen.last_lang),
            timer=lambda: schedule.status_text(listen.last_lang),
        )
    )
    schedule_task = asyncio.create_task(schedule.run(ring_now))  # timers, alarms, reminders: each second
    ring_watch_task = asyncio.create_task(watch_ring())
    alerts_task = asyncio.create_task(alerts.run(new_warning))  # weather warnings, every 10 minutes
    clock_task = asyncio.create_task(cards.keep_clock_fresh())  # the clock card, each minute
    purge_task = asyncio.create_task(_purge_daily(archive))  # old archive entries go
    camera_task = asyncio.create_task(_watch_camera(camera, head_camera))  # whether each has a camera
    privacy_task = asyncio.create_task(mirror.run())  # the head follows the body's privacy
    faces_task = asyncio.create_task(faces.run())  # eye contact: faces in the head camera
    panel = (
        WebPanel(cfg.web, server, runner, security, log_dir=cfg.resolve(cfg.logging.dir))
        if cfg.web.enabled
        else None
    )
    if panel:
        await panel.start()

        async def fov_done(text: str, ok: bool) -> None:
            await panel.announce(text, ok, "vision fov")

        runner.fov.on_done = fov_done
    cli_task = asyncio.create_task(interactive(runner, stop)) if use_cli else None
    try:
        await stop.wait()
    finally:
        log.info("shutting down")
        preload.cancel()
        stt_preload.cancel()
        alerts_task.cancel()
        schedule_task.cancel()
        ring_watch_task.cancel()
        for task in announcing:
            task.cancel()
        status_task.cancel()
        clock_task.cancel()
        purge_task.cancel()
        camera_task.cancel()
        privacy_task.cancel()
        faces_task.cancel()
        archive.close()
        if cli_task:
            cli_task.cancel()
            with contextlib.suppress(asyncio.CancelledError):
                await cli_task
        if panel:
            await panel.stop()
        await server.stop()
        latency.close()


async def _watch_camera(*cameras: BodyCamera) -> None:
    """Whether the body and the head have a camera (their /api/status), for the panel's buttons."""
    while True:
        for camera in cameras:
            with contextlib.suppress(Exception):
                await camera.refresh()
        await asyncio.sleep(10)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(prog="companion", description="JFG3rd-AI-Companion (Pi backend)")
    parser.add_argument("--config", type=Path, default=None, help="config file (default: config/config.yaml)")
    parser.add_argument("--no-cli", action="store_true", help="run without the interactive console")
    parser.add_argument("--log-level", default=None, help="override logging.level")
    parser.add_argument(
        "--reset-web-password",
        action="store_true",
        help="forget the login password set on the panel (stop the companion first); the next start "
        "uses web.password / COMPANION_WEB__PASSWORD, or makes one and logs it",
    )
    parser.add_argument(
        "--web-ca", action="store_true", help="show the robot CA's fingerprint and file, then exit"
    )
    args = parser.parse_args(argv)

    try:
        cfg = load_config(args.config)
    except ConfigError as exc:
        parser.error(str(exc))
    if args.reset_web_password:
        from companion.web.auth import HASH_NAME

        removed = SecretStore(cfg.resolve("state/secrets.json")).remove(HASH_NAME)
        print(
            "login password forgotten: start the companion; it uses web.password / COMPANION_WEB__PASSWORD "
            "(or makes one and logs it)"
            if removed
            else "no password was set on the panel: nothing to reset"
        )
        return 0
    if args.web_ca:
        from companion.web.certs import RobotCA

        ca = RobotCA(cfg.resolve("state/ca"))
        print(f"robot CA: {ca.folder / 'ca.crt'}\nSHA-256 {ca.fingerprint}")
        return 0
    setup_logging(args.log_level or cfg.logging.level, cfg.resolve(cfg.logging.dir))
    log.info(
        "pi-companion %s (llm model: %s, audio in=%s out=%s)",
        __version__,
        cfg.llm.model or "unset",
        cfg.audio.input,
        cfg.audio.output,
    )

    with contextlib.suppress(KeyboardInterrupt):
        asyncio.run(run(cfg, use_cli=not args.no_cli))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
