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
        hp.on_state(state(usb_mv=4300))  # near the line: no warning
        hp.on_state(state(usb_mv=4100))  # sagging
        hp.on_state(state(usb_mv=4300))  # still sagging (hysteresis)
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


def test_alerts_lost_low_back(monkeypatch):
    mono = [100.0]
    monkeypatch.setattr(power_mod.time, "monotonic", lambda: mono[0])
    hp = HeadPower(None)
    told = []
    hp.on_alert = lambda kind, reading: told.append(kind)
    hp.on_state(state(usb_mv=4600, battery_mv=4190))
    hp.on_state(state(usb_mv=0, battery_mv=4000))  # gone, not yet a minute
    mono[0] += 30
    hp.on_state(state(usb_mv=4600, battery_mv=4100))  # back within the minute: a plug swap
    assert told == [] and hp.status_text() is None
    hp.on_state(state(usb_mv=0, battery_mv=3950))
    mono[0] += 61
    hp.on_state(state(usb_mv=0, battery_mv=3940))
    assert told == ["lost"]
    assert hp.status_text() == "On battery 3.9V"
    assert len(hp.status_text().encode()) <= 15
    hp.on_state(state(usb_mv=0, battery_mv=3500))
    hp.on_state(state(usb_mv=0, battery_mv=3450))  # low only once
    hp.on_disconnect()  # the head ran flat: still "on battery" for the status bar
    assert hp.status_text() == "On battery"  # no reading while it is off
    hp.on_state(state(usb_mv=4600, battery_mv=3700))  # power back, the head started again
    assert told == ["lost", "low", "back"]
    assert hp.status_text() is None


def test_alert_handler_errors_are_contained(monkeypatch):
    mono = [0.0]
    monkeypatch.setattr(power_mod.time, "monotonic", lambda: mono[0])
    hp = HeadPower(None)

    def boom(kind, reading):
        raise RuntimeError("tts down")

    hp.on_alert = boom
    hp.on_state(state(usb_mv=0))
    mono[0] += 61
    hp.on_state(state(usb_mv=0))  # does not raise
    assert hp.on_battery


def test_alert_texts_fit():
    for kind in ("lost", "low", "back"):
        assert set(power_mod.ALERTS[kind]) == {"en", "de"}


def test_status_bar_shows_on_battery():
    import asyncio

    from companion.stackchan.protocol import MsgType, Role
    from companion.status_bar import announce_status

    sent = []
    the_session = object()

    class Server:
        def session(self, role: Role) -> object:
            return the_session

        async def send(self, kind: MsgType, to: Role, **fields: object) -> None:
            if kind == MsgType.COST:
                sent.append(fields)

    class Power:
        text = None

        def status_text(self):
            return self.text

    power = Power()

    async def run() -> None:
        task = asyncio.create_task(announce_status(Server(), None, poll_s=0.01, tz=None, power=power))
        await asyncio.sleep(0.05)
        power.text = "On battery 3.9V"
        await asyncio.sleep(0.05)
        power.text = None
        await asyncio.sleep(0.05)
        task.cancel()

    asyncio.run(run())
    assert sent[0] == {"text": "", "level": "ok"}
    assert {"text": "On battery 3.9V", "level": "over"} in sent
    assert sent[-1] == {"text": "", "level": "ok"}


def test_drain_while_plugged_in(monkeypatch):
    """2026-12-13: USB stuck at 4.41 V, the battery ran from 100 % to empty and the head went off."""
    hp = HeadPower(None)
    told = []
    hp.on_alert = lambda kind, _p: told.append(kind)
    mono = [0.0]
    monkeypatch.setattr(power_mod.time, "monotonic", lambda: mono[0])

    def feed(seconds, battery_mv, pattern):
        """One reading a second for `seconds`, base_ma taken in turn from `pattern`."""
        for i in range(int(seconds)):
            hp.on_state(state(usb_mv=4410, battery_mv=battery_mv, base_ma=pattern[i % len(pattern)]))
            mono[0] += 1

    feed(600, 4190, [-50])  # charging: nothing
    # Draining with a short dip every 20 s (the first version restarted its clock at each one).
    feed(100, 4100, [280] * 19 + [10])
    assert told == []  # the 5-minute average is still below 100 mA
    feed(100, 4000, [280] * 19 + [10])
    assert told == ["drain"]  # within about 2.5 minutes of a drain like the one of 12-13
    assert hp.status_text() == "Not charging"
    feed(60, 3600, [280])  # not yet low
    feed(5, 3540, [280])
    feed(5, 3500, [280])  # said once
    assert told == ["drain", "low"]
    feed(120, 3700, [-300])  # a working charger again: the average must fall first
    assert told == ["drain", "low"]
    feed(300, 3800, [-300])
    assert told == ["drain", "low", "charging"]
    assert hp.status_text() is None


def test_servo_load_is_no_drain(monkeypatch):
    """Moves draw from the battery for a while; on a working supply the average stays low."""
    hp = HeadPower(None)
    told = []
    hp.on_alert = lambda kind, _p: told.append(kind)
    mono = [0.0]
    monkeypatch.setattr(power_mod.time, "monotonic", lambda: mono[0])
    for i in range(3600):  # an hour: 20 s of moves at 250 mA in every minute, charging between
        hp.on_state(state(usb_mv=4600, battery_mv=4190, base_ma=250 if i % 60 < 20 else -60))
        mono[0] += 1
    assert told == []


def test_window_restarts_after_the_head_was_gone(monkeypatch):
    hp = HeadPower(None)
    told = []
    hp.on_alert = lambda kind, _p: told.append(kind)
    mono = [0.0]
    monkeypatch.setattr(power_mod.time, "monotonic", lambda: mono[0])
    for _ in range(200):
        hp.on_state(state(usb_mv=4410, battery_mv=3900, base_ma=250))
        mono[0] += 1
    hp.on_disconnect()
    mono[0] += 600
    for _ in range(200):  # 400 s of drain in all, but only 200 s since it came back
        hp.on_state(state(usb_mv=4410, battery_mv=3900, base_ma=250))
        mono[0] += 1
    assert told == []


def test_low_needs_a_low_charge_when_reported():
    """Under the servos' load the voltage fell below the limit at 58-70 % (2026-12-13)."""
    assert not power_mod._low({"battery_mv": 3430, "battery_pct": 70})
    assert power_mod._low({"battery_mv": 3510, "battery_pct": 24})
    assert power_mod._low({"battery_mv": 3500})  # no charge reported: the voltage alone
    assert not power_mod._low({"battery_mv": 3700, "battery_pct": 5})
