"""The body's camera, as the Pi uses it (M9, pulled forward 2026-12-04).

The body (P4X board, 2 MP MIPI-CSI camera, SC2336) takes a picture when asked over HTTP:
``GET http://<body>/api/camera.jpg`` gives a 1280 x 720 JPEG (403 while privacy is on, 503 without a
camera or while it is busy). Nothing is fetched without an explicit request: "what is this?", "scan",
the panel's buttons, the workspace page's "Take a picture", the body's menu. Pictures go to Claude as
a workspace attachment and stay only in the archive.
"""

from __future__ import annotations

import asyncio
import base64
import contextlib
import json
import logging
import time
import urllib.error
import urllib.request
from pathlib import Path
from typing import Any

from companion.stackchan.protocol import Role
from companion.workspace import Attachment

log = logging.getLogger(__name__)

TIMEOUT_S = 8.0  # the body takes ~1 s (plus the viewfinder's seconds); its own limit is 5 s + those
AIM_S = 3  # the viewfinder on the body before a photo, by default: 3, 2, 1 (a tap takes it at once)
COUNTDOWN_RANGE = (0, 5)
STATUS_EVERY_S = 30.0  # how often the Pi asks the body whether it has a camera


class CameraError(Exception):
    """Why there is no picture: kind is privacy | none | busy | offline | failed."""

    def __init__(self, kind: str, message: str) -> None:
        super().__init__(message)
        self.kind = kind


# What the robot says when it cannot take the picture.
SPOKEN = {
    "privacy": {
        "en": "Privacy is on, so my camera is off.",
        "de": "Die Privatsphäre ist an, meine Kamera ist aus.",
    },
    "none": {"en": "I have no camera.", "de": "Ich habe keine Kamera."},
    "busy": {"en": "One moment, my camera is busy.", "de": "Einen Moment, meine Kamera ist beschäftigt."},
    "offline": {"en": "I can't reach my camera.", "de": "Ich erreiche meine Kamera nicht."},
    "failed": {
        "en": "The picture didn't work. Please try again.",
        "de": "Das Bild hat nicht geklappt. Versuch es noch einmal.",
    },
}


def picture(jpeg: bytes, name: str = "camera picture") -> Attachment:
    """A JPEG as a workspace attachment (an image block for Claude)."""
    data = base64.b64encode(jpeg).decode()
    block = {"type": "image", "source": {"type": "base64", "media_type": "image/jpeg", "data": data}}
    return Attachment(name, "image/jpeg", jpeg, block)


def _get(url: str, timeout: float) -> tuple[int, bytes]:
    """Blocking GET (for asyncio.to_thread): the status code and the body; (0, b"") offline."""
    try:
        with urllib.request.urlopen(urllib.request.Request(url), timeout=timeout) as resp:
            return resp.status, resp.read(4_000_000)
    except urllib.error.HTTPError as exc:
        return exc.code, b""
    except (urllib.error.URLError, OSError, TimeoutError):
        return 0, b""


class BodyCamera:
    def __init__(self, server: Any, settings_path: Path | None = None, port: int = 80) -> None:
        self._server = server
        self._port = port
        self._path = settings_path
        self.sensor: str | None = None  # what the body reports ("none": no camera); None: not known yet
        self.sizes: list[str] = []  # the body's photo resolutions ("1920x1080", "1280x720")
        self.size: str | None = None  # the one in use
        self.countdown = AIM_S  # the viewfinder's seconds before a photo (0: none); saved on the Pi
        self._checked = 0.0
        self.pictures = 0
        self._load()

    def _load(self) -> None:
        if self._path is None:
            return
        with contextlib.suppress(OSError, ValueError, TypeError):
            data = json.loads(self._path.read_text())
            n = data.get("countdown")
            if isinstance(n, int) and COUNTDOWN_RANGE[0] <= n <= COUNTDOWN_RANGE[1]:
                self.countdown = n

    def set_countdown(self, seconds: int) -> str:
        lo, hi = COUNTDOWN_RANGE
        if not lo <= seconds <= hi:
            return f"countdown: {lo} to {hi} seconds"
        self.countdown = seconds
        if self._path is not None:
            self._path.parent.mkdir(parents=True, exist_ok=True)
            self._path.write_text(json.dumps({"countdown": seconds}))
        if not seconds:
            return "no countdown: the photo is taken at once (no viewfinder)"
        return f"countdown: {seconds} s of the viewfinder on the body before each photo"

    async def set_size(self, size: str) -> str:
        """The photo resolution, one of the body's sizes; the body saves it."""
        base = self._base()
        if base is None:
            return "the body is not connected"
        await self.refresh(force=True)
        if size not in self.sizes:
            return f"the camera has {', '.join(self.sizes) or 'no sizes'}"
        code, _ = await asyncio.to_thread(_get, f"{base}/api/camera/size?set={size}", 3.0)
        if code != 200:
            return f"the body refused {size} (HTTP {code})"
        self.size = size
        return f"photos at {size}" + (
            " (sharper text, about twice the Claude tokens)" if size == "1920x1080" else ""
        )

    def _base(self) -> str | None:
        session = self._server.session(Role.BODY)
        if session is None or not session.peer:
            return None
        return f"http://{session.peer[0]}:{self._port}"

    @property
    def available(self) -> bool:
        return self._base() is not None and self.sensor not in (None, "none")

    async def refresh(self, force: bool = False) -> None:
        """Ask the body (its /api/status) whether it has a camera; at most every STATUS_EVERY_S."""
        base = self._base()
        if base is None:
            self.sensor = None
            return
        if not force and time.monotonic() - self._checked < STATUS_EVERY_S:
            return
        self._checked = time.monotonic()
        code, body = await asyncio.to_thread(_get, f"{base}/api/status", 3.0)
        if code == 200:
            try:
                status = json.loads(body)
            except ValueError:
                status = {}
            camera = status.get("camera")
            self.sensor = camera if isinstance(camera, str) and camera else "none"
            sizes = status.get("camera_sizes")
            self.sizes = [s for s in sizes if isinstance(s, str)] if isinstance(sizes, list) else []
            size = status.get("camera_size")
            self.size = size if isinstance(size, str) and size else None

    def stream_url(self) -> str | None:
        """The body's live view (MJPEG), for the panel's browser (fetched straight from the body)."""
        base = self._base()
        return f"{base}/api/camera.mjpg" if base and self.available else None

    async def snapshot(self, aim_s: int = 0) -> Attachment:
        """A picture from the body camera; with aim_s, after that many seconds of the viewfinder."""
        base = self._base()
        if base is None:
            raise CameraError("offline", "the body is not connected")
        aim_s = max(0, min(5, aim_s))
        url = f"{base}/api/camera.jpg" + (f"?aim={aim_s}" if aim_s else "")
        code, body = await asyncio.to_thread(_get, url, TIMEOUT_S + aim_s)
        if code == 200 and body.startswith(b"\xff\xd8"):
            self.pictures += 1
            log.info("camera: a picture (%d KB)", len(body) // 1024)
            return picture(body)
        if code == 403:
            raise CameraError("privacy", "privacy is on: the camera takes no pictures")
        if code in (404, 503):
            await self.refresh(force=True)
            kind = "none" if self.sensor == "none" or code == 404 else "busy"
            raise CameraError(kind, "the body has no camera" if kind == "none" else "the camera is busy")
        if code == 0:
            raise CameraError("offline", "the body did not answer")
        raise CameraError("failed", f"the picture failed (HTTP {code})")
