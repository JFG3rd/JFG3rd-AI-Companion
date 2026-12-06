import logging

from companion.stackchan import power as power_mod
from companion.stackchan.power import HeadPower, describe


def state(**power):
    return {"type": "state", "power": power}


def test_describe_known_values_only():
    text = describe({"usb_mv": 5012, "battery_mv": 4105, "battery_pct": 87, "charging": True})
    assert text == "USB 5.01 V, battery 4.11 V 87 % charging"
    assert describe({"base_mv": 7400, "base_ma": -120}) == "base 7.40 V -120 mA"
    assert describe({}) == "no readings"


def test_csv_once_a_minute_with_header(tmp_path, monkeypatch):
    path = tmp_path / "logs" / "head_power.csv"
    hp = HeadPower(path)
    clock = [1000.0]
    monkeypatch.setattr(power_mod.time, "time", lambda: clock[0])
    hp.on_state(state(usb_mv=5000, charging=False))
    clock[0] += 10
    hp.on_state(state(usb_mv=4990))  # within the minute: not written
    clock[0] += 60
    hp.on_state(state(usb_mv=4980, base_mv=7400, base_ma=-50))
    lines = path.read_text().splitlines()
    assert lines[0] == power_mod.CSV_HEADER.strip()
    assert len(lines) == 3
    assert lines[1].endswith(",5000,,,0,,")
    assert lines[2].endswith(",4980,,,,7400,-50")


def test_csv_rotates(tmp_path, monkeypatch):
    path = tmp_path / "head_power.csv"
    path.write_text("x" * 20)
    monkeypatch.setattr(power_mod, "CSV_MAX_BYTES", 10)
    HeadPower(path).on_state(state(usb_mv=5000))
    assert (tmp_path / "head_power.csv.1").read_text() == "x" * 20
    assert path.read_text().startswith("time,")


def test_usb_warnings_once_per_change(caplog):
    hp = HeadPower(None)
    with caplog.at_level(logging.INFO, logger="companion.stackchan.power"):
        hp.on_state(state(usb_mv=5000))
        hp.on_state(state(usb_mv=4500))  # near the line: no warning
        hp.on_state(state(usb_mv=4300))  # sagging
        hp.on_state(state(usb_mv=4500))  # still sagging (hysteresis)
        hp.on_state(state(usb_mv=100))  # gone
        hp.on_state(state(usb_mv=5050))  # back
    texts = [r.getMessage() for r in caplog.records]
    assert len(texts) == 3
    assert "sagging" in texts[0] and "gone" in texts[1] and "back" in texts[2]


def test_disconnect_logs_last_reading(caplog):
    hp = HeadPower(None)
    hp.on_disconnect()  # nothing known: nothing logged
    hp.on_state({"type": "state"})  # no power: ignored
    hp.on_state(state(usb_mv=4100, battery_mv=3600))
    caplog.clear()
    with caplog.at_level(logging.WARNING, logger="companion.stackchan.power"):
        hp.on_disconnect()
        hp.on_disconnect()  # only once
    texts = [r.getMessage() for r in caplog.records]
    assert len(texts) == 1
    assert "USB 4.10 V" in texts[0] and "battery 3.60 V" in texts[0]
