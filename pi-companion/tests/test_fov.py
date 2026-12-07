"""Measuring the head camera's view and the pitch degrees (vision/fov.py), with made-up poses."""

from __future__ import annotations

import math

import pytest

from companion.vision import fov
from companion.vision.fov import FovCalibration, Sample, solve


def offset(angle_deg: float, fov_deg: float) -> float:
    """Where a face angle_deg off the camera's axis shows in the picture (-1..1)."""
    return math.tan(math.radians(angle_deg)) / math.tan(math.radians(fov_deg / 2))


def poses(hfov: float, pitch_scale: float, x_sign: int = 1) -> list[Sample]:
    vfov = 2 * math.degrees(math.atan(0.75 * math.tan(math.radians(hfov / 2))))
    face_yaw, face_pitch = 4.0, 27.0  # where the face is (real degrees)
    out = []
    for yaw, pitch in ((0, 20), (-10, 20), (10, 20), (0, 28), (0, 12)):
        real_pitch = 20 + (pitch - 20) * pitch_scale
        x = x_sign * offset(face_yaw - yaw, hfov)
        y = -offset(face_pitch - real_pitch, vfov)
        out.append(Sample(yaw, pitch, x, y, 5))
    return out


def test_finds_the_field_of_view_and_real_pitch_degrees():
    r = solve(poses(66.0, 1.0))
    assert r.hfov == pytest.approx(66.0, abs=0.3) and r.x_sign == 1
    assert r.pitch_scale == pytest.approx(1.0, abs=0.03)
    assert r.yaw_spread < 0.1 and "pitch degrees are real" in r.text()
    assert r.moved == 0.0 and "too much" not in r.text()


def test_says_when_the_face_moved_between_visits():
    samples = poses(66.0, 1.0)
    first = samples[0]
    samples.append(Sample(first.yaw, first.pitch, first.x + 0.1, first.y, 5))
    r = solve(samples)
    assert r.moved == pytest.approx(0.1, abs=0.001) and "too much" in r.text()


def test_finds_half_size_pitch_degrees_and_a_mirrored_picture():
    r = solve(poses(58.0, 0.5, x_sign=-1))
    assert r.hfov == pytest.approx(58.0, abs=0.3) and r.x_sign == -1
    assert r.pitch_scale == pytest.approx(0.5, abs=0.05)
    assert "0.5" in r.text()


def test_needs_two_yaws_and_two_pitches():
    with pytest.raises(ValueError):
        solve([Sample(0, 20, 0.1, 0.1, 3), Sample(0, 28, 0.1, 0.3, 3)])


async def test_the_outcome_is_announced_and_the_head_given_back(monkeypatch):
    for name in ("APPROACH_S", "SETTLE_S", "SAMPLE_S"):
        monkeypatch.setattr(fov, name, 0.01)
    sent: list[str] = []

    class Server:
        state = type("S", (), {"last_state": {"head": {"yaw_deg": 0, "pitch_deg": 20}}})()

        def session(self, role):
            return type("Session", (), {"trusted": True})()

        async def request(self, msg_type, *args, **fields):
            sent.append(str(msg_type))
            return {"ok": True}

    class Relay:  # no frames: nobody in front of the head
        def watch(self, send, ended):
            return object()

        async def leave(self, viewer):
            pass

    class Detector:
        def detect(self, jpeg):
            return []

    told: list[tuple[str, bool]] = []

    async def done(text: str, ok: bool) -> None:
        told.append((text, ok))

    cal = FovCalibration(Server(), Relay(), Detector())
    cal.on_done = done
    assert "shows here when it is done" in cal.start()
    await cal._task
    assert told == [("vision fov failed: no face seen (sit in front of the head, light on the face)", False)]
    assert sent[-1] == "auto"  # the head follows people again
