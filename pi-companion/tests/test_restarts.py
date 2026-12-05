"""Why the head restarted (stackchan/restarts.py)."""

from companion.stackchan.restarts import describe


def test_a_long_running_head_is_just_a_reconnect():
    assert describe({"uptime_ms": 9_000_000, "reset_reason": "panic"}) is None
    assert describe({}) is None


def test_fresh_start_with_previous_run_and_crash():
    text = describe(
        {
            "uptime_ms": 60_000,
            "reset_reason": "task watchdog",
            "previous_run": {
                "uptime_s": 32_760,
                "wifi": True,
                "link": False,
                "link_down_s": 32_400,
                "rssi": -74,
                "min_heap": 40_000,
            },
            "crash_dump": {
                "task": "net",
                "pc": "0x42001234",
                "backtrace": ["0x42001234", "0x42005678"],
                "elf_sha": "abcd",
            },
        }
    )
    assert text is not None
    assert text.startswith("the head restarted: task watchdog; the previous run lasted 9.1 h")
    assert "Pi link down 540 min" in text
    assert "task net at 0x42001234, backtrace 0x42001234 0x42005678 (build abcd)" in text


def test_power_on_without_extras():
    assert describe({"uptime_ms": 5_000, "reset_reason": "power on"}) == "the head restarted: power on"
