"""Unit tests: config loading, CLI parsing, latency tracker, target state."""

import json

import pytest

from companion.cli import HELP, Command, CommandError, help_text, parse_command
from companion.config import ConfigError, load_config
from companion.radar.target_state import TargetState
from companion.services.latency import LatencyTracker
from companion.stackchan.protocol import Presence

# ---------------------------------------------------------------- config


def test_default_config_file_loads():
    cfg = load_config(env={})
    assert cfg.stackchan.listen_port == 8765
    assert cfg.stackchan.path == "/stackchan"
    assert cfg.llm.model is None
    assert cfg.resolve("logs").name == "logs"


def test_env_overrides_and_claude_model():
    cfg = load_config(
        env={
            "COMPANION_STACKCHAN__LISTEN_PORT": "9001",
            "CLAUDE_MODEL": "some-model",
            "COMPANION_LATENCY__ENABLED": "false",
        }
    )
    assert cfg.stackchan.listen_port == 9001
    assert cfg.llm.model == "some-model"
    assert cfg.latency.enabled is False


def test_config_rejects_bad_values(tmp_path):
    with pytest.raises(ConfigError):
        load_config(env={"COMPANION_AUDIO__INPUT": "bluetooth"})
    with pytest.raises(ConfigError):
        load_config(env={"COMPANION_STACKCHAN__LISTEN_PORT": "eighty"})
    bad = tmp_path / "config" / "c.yaml"
    bad.parent.mkdir()
    bad.write_text("stackchan:\n  lisen_port: 1\n")
    with pytest.raises(ConfigError, match="lisen_port"):
        load_config(bad, env={})


# ---------------------------------------------------------------- CLI parsing


@pytest.mark.parametrize(
    ("line", "expected"),
    [
        ("look 0.3 -0.1", Command("look", (0.3, -0.1))),
        ("  HEAD 15 8 ", Command("head", (15.0, 8.0))),
        ("head -10 5 0.2", Command("head", (-10.0, 5.0, 0.2))),
        ("auto", Command("auto")),
        ("selftest", Command("selftest")),
        ("exit", Command("quit")),
        ("?", Command("help")),
        ("Hilfe", Command("help")),
        ("help Voice", Command("help", ("Voice",))),
        ("ping", Command("ping")),
        ("ping BODY", Command("ping", ("body",))),
        ("devices", Command("devices")),
        ("emotion Happy", Command("emotion", ("happy",))),
        ("emotion sad 0.3", Command("emotion", ("sad", 0.3))),
        ("body show  Hello  there ", Command("body", ("show", "Hello  there"))),
        ("body clear", Command("body", ("clear",))),
        ("body status", Command("body", ("status",))),
    ],
)
def test_parse_command(line, expected):
    assert parse_command(line) == expected


def test_parse_blank():
    assert parse_command("   ") is None


@pytest.mark.parametrize(
    "line",
    [
        "dance",
        "look 1",
        "look 2 0",
        "look a b",
        "head 1",
        "auto now",
        "ping tail",
        "emotion",
        "emotion furious",
        "emotion happy 2",
        "body",
        "body show",
        "body dance",
        "body clear now",
    ],
)
def test_parse_command_errors(line):
    with pytest.raises(CommandError):
        parse_command(line)


# ---------------------------------------------------------------- latency


def test_latency_marks_intervals_and_file(tmp_path):
    now = [10.0]
    tracker = LatencyTracker(tmp_path / "lat.jsonl", clock=lambda: now[0])
    tracker.mark("end_of_speech", turn="t1")
    now[0] = 10.35
    tracker.mark("claude_first_token", turn="t1")
    assert tracker.interval("claude_ttft", "end_of_speech", "claude_first_token", turn="t1") == pytest.approx(
        350
    )
    assert tracker.interval("missing", "a", "b") is None
    for v in (10, 20, 30, 40, 100):
        tracker.record("rtt", v)
    s = tracker.summary()
    assert s["rtt"]["count"] == 5 and s["rtt"]["p50"] == 30 and s["rtt"]["p95"] == 100
    tracker.close()
    records = [json.loads(line) for line in (tmp_path / "lat.jsonl").read_text().splitlines()]
    assert records[2]["event"] == "claude_ttft" and records[2]["dur_ms"] == pytest.approx(350)


def test_latency_disabled_writes_nothing(tmp_path):
    tracker = LatencyTracker(tmp_path / "lat.jsonl", enabled=False)
    tracker.mark("x")
    tracker.record("y", 1)
    assert tracker.summary() == {}
    assert not (tmp_path / "lat.jsonl").exists()


def test_latency_file_rotates_by_size(tmp_path):
    path = tmp_path / "lat.jsonl"
    tracker = LatencyTracker(path, max_bytes=300, backups=2)
    for i in range(40):
        tracker.record("rtt", i)
    tracker.close()
    names = sorted(p.name for p in tmp_path.iterdir())
    assert names == ["lat.jsonl", "lat.jsonl.1", "lat.jsonl.2"]
    assert all(p.stat().st_size < 400 for p in tmp_path.iterdir())
    # The newest record is in the live file, the ones before it in .1, then .2.
    last = json.loads(path.read_text().splitlines()[-1])
    first_live = json.loads(path.read_text().splitlines()[0])
    last_old = json.loads((tmp_path / "lat.jsonl.1").read_text().splitlines()[-1])
    assert last["dur_ms"] == 39 and last_old["dur_ms"] == first_live["dur_ms"] - 1


# ---------------------------------------------------------------- target state


def test_target_state_staleness():
    now = [0.0]
    ts = TargetState(stale_after_s=3.0, clock=lambda: now[0])
    assert ts.is_stale and ts.active is None
    ts.update(
        Presence.from_msg({"targets": 1, "active_target": 0, "list": [{"id": 0, "x_mm": 5, "y_mm": 900}]})
    )
    assert ts.occupied and ts.active.y_mm == 900
    now[0] = 4.0
    assert ts.is_stale and not ts.occupied and ts.active is None


def test_help_lists_every_command_and_filters_by_word() -> None:
    full = help_text()
    assert full.splitlines()[0].startswith("All commands")
    commands = HELP.split("\n\n", 1)[1].splitlines()
    assert all(line in full.splitlines() for line in commands)  # the whole list, nothing left out
    assert "Interactive" not in full
    voice = help_text("voice")  # the entries starting with the word
    assert voice.startswith("voice [list") and "volume" not in voice
    assert "listen model" in help_text("whisper")  # else any entry mentioning it
    assert help_text("nonsense").startswith("no command mentions")
    assert "\nquit" in full and "\nquit" not in help_text(panel=True)  # quit cannot run on the panel
