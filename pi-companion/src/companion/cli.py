"""Interactive development console for driving the StackChan from the Pi.

status              link, device, radar and motion summary
diag                full radar/link diagnostics from the StackChan
ping                measure round-trip latency
look X Y            gaze target, -1..1 (x: left..right, y: down..up) -> MANUAL_GAZE
head YAW PITCH [S]  explicit head pose in degrees, speed 0..1       -> MANUAL_HEAD
auto                return head ownership to AUTO_TRACK
selftest            run the servo self-test (small, slow movements)
latency             latency summary (p50/p95) collected so far
help                this text
quit                exit
"""

from __future__ import annotations

import asyncio
import json
import logging
import sys
import threading
from dataclasses import dataclass

from companion.services.latency import LatencyTracker
from companion.stackchan.protocol import MsgType, head_fields, look_fields
from companion.stackchan.websocket import NotConnectedError, StackChanServer

log = logging.getLogger(__name__)

HELP = __doc__.strip()

_ARITY: dict[str, tuple[int, int]] = {
    "status": (0, 0),
    "diag": (0, 0),
    "ping": (0, 0),
    "look": (2, 2),
    "head": (2, 3),
    "auto": (0, 0),
    "selftest": (0, 0),
    "latency": (0, 0),
    "help": (0, 0),
    "quit": (0, 0),
}
_ALIASES = {"exit": "quit", "q": "quit", "?": "help"}
_NUMERIC = {"look", "head"}


class CommandError(ValueError):
    pass


@dataclass(frozen=True)
class Command:
    name: str
    args: tuple[float, ...] = ()


def parse_command(line: str) -> Command | None:
    """Parse one console line. Returns None for blank lines."""
    parts = line.strip().split()
    if not parts:
        return None
    name = _ALIASES.get(parts[0].lower(), parts[0].lower())
    if name not in _ARITY:
        raise CommandError(f"unknown command {parts[0]!r} (try 'help')")
    lo, hi = _ARITY[name]
    raw_args = parts[1:]
    if not lo <= len(raw_args) <= hi:
        raise CommandError(f"{name}: expected {lo if lo == hi else f'{lo}-{hi}'} argument(s)")
    if name in _NUMERIC:
        try:
            args = tuple(float(a) for a in raw_args)
        except ValueError as exc:
            raise CommandError(f"{name}: arguments must be numbers") from exc
        if name == "look" and not all(-1.0 <= a <= 1.0 for a in args):
            raise CommandError("look: x and y must be within -1..1")
        return Command(name, args)
    return Command(name)


class CommandRunner:
    def __init__(self, server: StackChanServer, latency: LatencyTracker | None = None) -> None:
        self._server = server
        self._latency = latency

    async def run(self, cmd: Command) -> str:
        try:
            return await self._run(cmd)
        except NotConnectedError:
            return "StackChan is not connected"
        except TimeoutError:
            return f"{cmd.name}: no reply from StackChan (timeout)"

    async def _run(self, cmd: Command) -> str:
        server = self._server
        match cmd.name:
            case "help":
                return HELP
            case "status":
                return "\n".join(f"{k:>9}: {v}" for k, v in server.state.snapshot().items())
            case "diag":
                reply = await server.request(MsgType.GET_DIAG)
                return json.dumps({k: reply[k] for k in ("radar", "link") if k in reply}, indent=2)
            case "ping":
                return f"rtt {await server.ping():.1f} ms"
            case "look":
                x, y = cmd.args
                return _ack_text(await server.request(MsgType.LOOK, **look_fields(x, y)), "MANUAL_GAZE")
            case "head":
                yaw, pitch, *rest = cmd.args
                fields = head_fields(yaw, pitch, rest[0] if rest else 0.5)
                return _ack_text(await server.request(MsgType.HEAD, **fields), "MANUAL_HEAD")
            case "auto":
                return _ack_text(await server.request(MsgType.AUTO), "AUTO_TRACK")
            case "selftest":
                return _ack_text(await server.request(MsgType.SELFTEST), "servo self-test running")
            case "latency":
                summary = self._latency.summary() if self._latency else {}
                if not summary:
                    return "no latency samples yet"
                return "\n".join(
                    f"{name}: n={s['count']} last={s['last']:.1f} p50={s['p50']:.1f} p95={s['p95']:.1f} ms"
                    for name, s in sorted(summary.items())
                )
        raise CommandError(f"unhandled command {cmd.name}")


def _ack_text(reply: dict, ok_text: str) -> str:
    if reply.get("ok"):
        return f"ok: {ok_text}"
    return f"refused: {reply.get('error', 'unknown error')}"


async def interactive(runner: CommandRunner, stop: asyncio.Event) -> None:
    """Read commands from stdin until 'quit', EOF or `stop` is set.

    stdin is read on a daemon thread so a pending readline never blocks the
    event loop or process shutdown.
    """
    loop = asyncio.get_running_loop()
    lines: asyncio.Queue[str | None] = asyncio.Queue()

    def reader() -> None:
        for line in sys.stdin:
            loop.call_soon_threadsafe(lines.put_nowait, line)
        loop.call_soon_threadsafe(lines.put_nowait, None)

    threading.Thread(target=reader, name="cli-stdin", daemon=True).start()
    print("pi-companion console - type 'help'", flush=True)
    while not stop.is_set():
        line = await lines.get()
        if line is None:
            break
        try:
            cmd = parse_command(line)
        except CommandError as exc:
            print(exc, flush=True)
            continue
        if cmd is None:
            continue
        if cmd.name == "quit":
            break
        print(await runner.run(cmd), flush=True)
    stop.set()
