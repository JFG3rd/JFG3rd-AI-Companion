"""The Logs page's collector (companion/logview.py): parsing every log, and the time sync."""

from __future__ import annotations

import json
from datetime import UTC, datetime

from companion import logview


def local(text: str) -> float:
    return datetime.strptime(text, "%Y-%m-%d %H:%M:%S").timestamp()


def test_pi_lines_with_a_traceback():
    entries = logview.parse_pi(
        [
            "2026-12-07 08:56:03.777 WARNING companion.stackchan.websocket: StackChan disconnected",
            "Traceback (most recent call last):",
            '  File "x.py", line 1',
            "2026-12-07 08:56:05.577 INFO  companion.stackchan.websocket: session with head",
        ]
    )
    assert [e.level for e in entries] == ["W", "I"]
    assert entries[0].ts == local("2026-12-07 08:56:03") + 0.777
    assert "Traceback" in entries[0].text and entries[0].text.count("\n") == 2


def test_head_lines_are_put_on_the_pi_clock():
    text = (
        "[  1000][I][App.cpp:160] begin(): [App] StackChan firmware 0.1.0\r\n"
        "[  2500][W][WebSocketBridge.cpp:399] onWsEvent(): [WSBridge] WebSocket disconnected\n"
        "  a continuation\n"
        "E (3000) esp-tls: mbedtls_ssl_handshake returned -0x7780\n"
    )
    entries = logview.parse_device("head", text, started_at=1000.0)
    assert [(e.up_ms, e.level) for e in entries] == [(1000, "I"), (2500, "W"), (3000, "E")]
    assert [e.ts for e in entries] == [1001.0, 1002.5, 1003.0]
    assert entries[0].text == "[App] StackChan firmware 0.1.0"
    assert entries[1].text.endswith("\n  a continuation")
    assert entries[2].text == "[esp-tls] mbedtls_ssl_handshake returned -0x7780"
    # The clock not known: the device's own count stays, no Pi time.
    assert logview.parse_device("head", text, None)[0].ts is None


def test_body_lines_with_colours():
    entries = logview.parse_device("body", "\x1b[0;32mI (5000) app: hello\x1b[0m\n", 100.0)
    assert entries[0].ts == 105.0 and entries[0].text == "[app] hello"


def test_fetch_device_syncs_from_the_uptime():
    calls = []

    def get(url: str, timeout: float) -> tuple[int, bytes]:
        calls.append(url)
        if url.endswith("/api/status"):
            return 200, json.dumps({"uptime_ms": 60_000}).encode()
        return 200, b"[ 59000][I][a.cpp:1] f(): [T] one second before the status\n"

    entries, info = logview.fetch_device("head", "https://head", get)
    assert calls == ["https://head/api/status", "https://head/api/log"]
    assert info["ok"] and abs(info["started_at"] + 60 - entries[0].ts - 1) < 0.5
    assert info["sync_error_ms"] >= 0


def test_fetch_device_old_firmware_and_offline():
    assert logview.fetch_device("head", None)[1] == {"ok": False, "error": "not connected"}

    def old(url: str, timeout: float) -> tuple[int, bytes]:
        return (200, b"{}") if url.endswith("status") else (404, b"")

    assert "update" in logview.fetch_device("body", "http://body", old)[1]["error"]


def test_power_and_latency(tmp_path):
    power = logview.parse_power(
        [
            "time,usb_mv,battery_mv,battery_pct,charging,base_mv,base_ma",
            "2026-12-07T10:02:34,4100,4192,100,1,4186,-28",
        ]
    )
    assert power[0].level == "W" and power[0].ts == local("2026-12-07 10:02:34")
    assert "USB 4.10 V" in power[0].text and "charging" in power[0].text
    lat = logview.parse_latency(
        ['{"ts":"2026-12-07T09:04:10.255+00:00","kind":"duration","event":"body_rtt","dur_ms":51}', "junk"]
    )
    assert len(lat) == 1 and lat[0].text == "body_rtt 51 ms"
    assert lat[0].ts == datetime(2026, 12, 7, 9, 4, 10, 255000, tzinfo=UTC).timestamp()


def test_read_tail_drops_the_cut_line(tmp_path):
    path = tmp_path / "x.log"
    path.write_text("".join(f"line {i}\n" for i in range(1000)))
    lines = logview.read_tail(path, 100)
    assert lines[-1] == "line 999" and all(line.startswith("line ") for line in lines)
    assert len(lines) < 15


def test_read_tail_reaches_into_the_rotated_file(tmp_path):
    (tmp_path / "x.log.1").write_text("".join(f"old {i}\n" for i in range(100)))
    (tmp_path / "x.log").write_text("new 0\nnew 1\n")
    lines = logview.read_tail_rotated(tmp_path / "x.log", 100)
    assert lines[-2:] == ["new 0", "new 1"] and lines[-3] == "old 99"
    assert all(line.startswith(("old ", "new ")) for line in lines)


async def test_collect_merges_and_limits(tmp_path):
    (tmp_path / "companion.log").write_text(
        "".join(f"2026-12-07 08:00:{i:02d}.000 INFO  x: pi {i}\n" for i in range(30))
    )
    got = await logview.collect(["pi", "head", "bogus"], tmp_path, {"head": None}, limit=10)
    assert got["sources"]["pi"] == {"ok": True, "count": 10}
    assert got["sources"]["head"]["error"] == "not connected"
    assert [e["text"] for e in got["entries"]][-1] == "x: pi 29" and len(got["entries"]) == 10
    assert set(got["sources"]) == {"pi", "head"}
