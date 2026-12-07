"""Eye contact: faces found on the Pi in the head camera's live view (M9 slice 2, 2026-12-06).

Finding faces on the head itself did not fit (the framework's ESP-DL lacks layers the model needs, and it cost
the head ~10 KB of internal RAM), so the Pi does it. The head stamps each live frame with where it pointed
(the part header ``X-Head: yaw,pitch,ms``); the Pi finds the face and sends it back as ``face`` with that
stamp, and the head turns the face's place in the picture into a small correction of where the radar says
the person is (stackchan-firmware lib/EyeContact).

The detector sits behind ``FaceDetector``: OpenCV's YuNet on the CPU now (``vision.backend: cpu``), the
Hailo-8L when the companion moves to the Hailo Pi 5 (``hailo``, the Pi swap in M12). Nothing else changes.

It runs only while it is useful and allowed: eye contact on, privacy off, the radar sees someone, and the head
is connected, following people (AUTO_TRACK). It stops 10 s after that ends. The head shows its camera symbol
while its camera is on; no picture is kept or leaves the Pi.
"""

from __future__ import annotations

import asyncio
import contextlib
import json
import logging
import threading
import time
from collections.abc import Callable
from dataclasses import dataclass
from pathlib import Path
from typing import Any, Protocol

from companion.stackchan.protocol import MsgType, Role

log = logging.getLogger(__name__)

STOP_AFTER_S = 10.0  # the stream stops this long after the conditions end
RETRY_S = 3.0  # after the head ended a stream (5 minutes, privacy) while still wanted
POLL_S = 1.0


@dataclass
class Face:
    cx: float  # the centre, 0..1 of the image width
    cy: float  # 0..1 of the height, down
    w: float  # the width, 0..1 of the image width
    h: float
    score: float


class FaceDetector(Protocol):
    name: str

    def detect(self, jpeg: bytes) -> list[Face]: ...


class YuNetDetector:
    """OpenCV's YuNet (cv2.FaceDetectorYN): small, fast on the Pi 5's CPU, good for 320x240 frames."""

    name = "cpu (OpenCV YuNet)"

    def __init__(self, model: Path, score: float = 0.7) -> None:
        import cv2  # the optional extra "vision" (opencv-python-headless)
        import numpy as np

        self._cv2, self._np = cv2, np
        self._size = (320, 240)
        self._net = cv2.FaceDetectorYN.create(str(model), "", self._size, score, 0.3, 50)
        # One caller at a time: the net keeps its buffers between calls, and two threads at once (eye
        # contact and `vision fov`) failed in OpenCV ("buf.shape() == m.shape()", 2026-12-07).
        self._lock = threading.Lock()

    def detect(self, jpeg: bytes) -> list[Face]:
        cv2, np = self._cv2, self._np
        img = cv2.imdecode(np.frombuffer(jpeg, np.uint8), cv2.IMREAD_COLOR)
        if img is None:
            return []
        h, w = img.shape[:2]
        with self._lock:
            if (w, h) != self._size:
                self._size = (w, h)
                self._net.setInputSize(self._size)
            _, rows = self._net.detect(img)
        if rows is None:
            return []
        faces = []
        for r in rows:  # x, y, w, h, 5 landmarks (x, y), score; numpy floats -> plain floats (JSON)
            x, y, bw, bh = (float(v) for v in r[:4])
            faces.append(Face((x + bw / 2) / w, (y + bh / 2) / h, bw / w, bh / h, float(r[-1])))
        return faces


def make_detector(backend: str, model: Path, score: float) -> tuple[FaceDetector | None, str]:
    """(the detector, or None and why not)."""
    if backend == "hailo":
        return None, "the Hailo backend comes with the Pi swap (vision.backend: cpu until then)"
    if backend != "cpu":
        return None, f"unknown vision.backend {backend!r}"
    if not model.exists():
        return None, f"no face model ({model.name}): run tools/get_vision.sh"
    try:
        return YuNetDetector(model, score), ""
    except ImportError:
        return None, "OpenCV is not installed: run tools/get_vision.sh"
    except Exception as exc:  # a broken model file
        return None, f"the face detector did not start ({exc})"


def pick(faces: list[Face]) -> Face | None:
    """The face to look at: the biggest (the nearest person), ties to the most central."""
    if not faces:
        return None
    return max(faces, key=lambda f: (round(f.w, 2), -abs(f.cx - 0.5)))


def parse_stamp(head: dict[str, str] | None) -> tuple[float, float, int] | None:
    """The head's ``X-Head: yaw,pitch,ms`` part header -> (yaw, pitch, ms); None if missing or garbled."""
    if not head or "x-head" not in head:
        return None
    try:
        yaw, pitch, ms = head["x-head"].split(",")
        return float(yaw), float(pitch), int(ms)
    except ValueError:
        return None


def face_fields(face: Face | None, stamp: tuple[float, float, int]) -> dict[str, Any]:
    if face is None:
        return {"seen": False}
    yaw, pitch, ms = stamp
    clip = lambda v: max(-1.0, min(1.0, v))  # noqa: E731
    return {
        "seen": True,
        "x": round(clip(face.cx * 2 - 1), 3),
        "y": round(clip(face.cy * 2 - 1), 3),
        "size": round(max(0.0, min(1.0, face.w)), 3),
        "score": round(max(0.0, min(1.0, face.score)), 3),
        "yaw": round(max(-180.0, min(180.0, yaw)), 2),
        "pitch": round(max(-90.0, min(90.0, pitch)), 2),
        "ms": ms,
    }


class FaceFinder:
    def __init__(
        self,
        server: Any,
        relay: Any,
        privacy_off: Callable[[], bool],
        detector: FaceDetector | None,
        why_no_detector: str = "",
        settings_path: Path | None = None,
        clock: Callable[[], float] = time.monotonic,
    ) -> None:
        self._server = server
        self._relay = relay  # the head camera's LiveRelay (shared with the panel's live view)
        self._privacy_off = privacy_off
        self._detector = detector
        self._why_no_detector = why_no_detector
        self._path = settings_path
        self._clock = clock
        self.enabled = True
        self._viewer: Any = None
        self._unwanted_since: float | None = None
        self._retry_at = 0.0
        self._busy = False
        self.why = "starting"
        self.frames = 0
        self.faces_seen = 0
        self.detect_ms = 0.0
        self.last_faces: list[Face] = []
        self._fps_t0 = clock()
        self._fps_n = 0
        self.fps = 0.0
        self._load()

    # ------------------------------------------------------------------ settings and status

    def _load(self) -> None:
        if self._path is None:
            return
        with contextlib.suppress(OSError, ValueError, TypeError):
            on = json.loads(self._path.read_text()).get("faces")
            if isinstance(on, bool):
                self.enabled = on

    def set_enabled(self, on: bool) -> str:
        self.enabled = on
        if self._path is not None:
            self._path.parent.mkdir(parents=True, exist_ok=True)
            self._path.write_text(json.dumps({"faces": on}))
        return (
            "eye contact on: the head camera finds faces while someone is near" if on else "eye contact off"
        )

    def status(self) -> dict[str, Any]:
        return {
            "enabled": self.enabled,
            "running": self._viewer is not None,
            "why": self.why,
            "backend": self._detector.name if self._detector else None,
            "fps": round(self.fps, 1),
            "detect_ms": round(self.detect_ms, 1),
            "frames": self.frames,
            "faces_seen": self.faces_seen,
            "faces": [
                [round(f.cx, 3), round(f.cy, 3), round(f.w, 3), round(f.h, 3)] for f in self.last_faces
            ],
        }

    # ------------------------------------------------------------------ when it runs

    def wanted(self) -> tuple[bool, str]:
        if not self.enabled:
            return False, "off"
        if self._detector is None:
            return False, self._why_no_detector or "no face detector"
        if not self._privacy_off():
            return False, "privacy is on"
        session = self._server.session(Role.HEAD)
        if session is None or not getattr(session, "trusted", False):
            return False, "the head is not connected (paired)"
        state = getattr(self._server.state, "last_state", None) or {}
        if state.get("still") is True:
            return False, "the head holds still"
        if state.get("owner") != "AUTO_TRACK" or not (state.get("attention") or {}).get("enabled"):
            return False, "the head is not following people"
        if not self._server.state.radar.occupied:
            return False, "nobody near (radar)"
        return True, "looking"

    async def run(self) -> None:
        while True:
            await asyncio.sleep(POLL_S)
            try:
                await self.step()
            except Exception:  # never take the companion down for this
                log.exception("face finder step failed")

    async def step(self) -> None:
        want, why = self.wanted()
        now = self._clock()
        if want:
            self._unwanted_since = None
            if self._viewer is None and now >= self._retry_at:
                self._viewer = self._relay.watch(self._on_frame, self._ended)
                log.info(
                    "eye contact: looking for faces (%s)", self._detector.name if self._detector else "?"
                )
            self.why = why if self._viewer is not None else "waiting to retry"
            return
        self.why = why
        if self._viewer is None:
            return
        if self._unwanted_since is None:
            self._unwanted_since = now
        if now - self._unwanted_since >= STOP_AFTER_S or why in ("off", "privacy is on"):
            await self._stop(why)

    async def _stop(self, why: str) -> None:
        viewer, self._viewer = self._viewer, None
        if viewer is not None:
            await self._relay.leave(viewer)
            log.info("eye contact: stopped (%s)", why)
            with contextlib.suppress(Exception):
                await self._server.send(MsgType.FACE, to=Role.HEAD, seen=False)
        self.last_faces = []

    async def _ended(self, why: str) -> None:
        self._viewer = None
        self._retry_at = self._clock() + RETRY_S
        self.last_faces = []
        log.info("eye contact: the head's stream ended (%s)", why)

    async def _on_frame(self, frame: bytes) -> None:
        if self._busy or self._detector is None:
            return  # the detector is still on the last one: this frame is dropped
        stamp = parse_stamp(getattr(frame, "head", None))
        if stamp is None:
            return  # an older head without the stamp: no use
        self._busy = True
        try:
            t0 = time.perf_counter()
            faces = await asyncio.to_thread(self._detector.detect, bytes(frame))
            self.detect_ms = (time.perf_counter() - t0) * 1000
        finally:
            self._busy = False
        self.frames += 1
        self._fps_n += 1
        now = self._clock()
        if now - self._fps_t0 >= 5.0:
            self.fps, self._fps_t0, self._fps_n = self._fps_n / (now - self._fps_t0), now, 0
        self.last_faces = faces
        face = pick(faces)
        if face is not None:
            self.faces_seen += 1
        if self._viewer is None:
            return  # stopped meanwhile
        with contextlib.suppress(Exception):
            await self._server.send(MsgType.FACE, to=Role.HEAD, **face_fields(face, stamp))
