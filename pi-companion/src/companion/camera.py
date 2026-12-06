"""The body's camera, as the Pi uses it (M9, pulled forward 2026-12-04).

The body (P4X board, 2 MP MIPI-CSI camera, SC2336) takes a picture when asked over HTTP:
``GET http://<body>/api/camera.jpg`` gives a 1280 x 720 JPEG (403 while privacy is on, 503 without a
camera or while it is busy). Nothing is fetched without an explicit request: "what is this?", "scan",
the panel's buttons, the workspace page's "Take a picture", the body's menu. Pictures go to Claude as
a workspace attachment and stay only in the archive.

The camera key (2026-12-05): every camera route on the body needs the header ``X-Camera-Key``, else
401. The Pi makes the key once (``state/secrets.json``, mode 600, never logged) and sends it on every
body session (``camera_key``); the panel's live view goes through the Pi (camera_live.py), so no
browser ever gets the key.

The head's camera (2026-12-06): the CoreS3's GC0308 in the face, 640 x 480, the same routes and the same
key (``camera_key`` goes to both devices). ``BodyCamera(role=Role.HEAD)``: no viewfinder, no sizes. It
answers *What do you see?* / *Look at me*; the body keeps *What is this?* and *Scan*.
"""

from __future__ import annotations

import asyncio
import base64
import contextlib
import json
import logging
import secrets
import ssl
import time
from pathlib import Path
from typing import Any

from companion.stackchan import device_web
from companion.stackchan.protocol import MsgType, Role
from companion.workspace import Attachment

log = logging.getLogger(__name__)

TIMEOUT_S = 8.0  # the body takes ~1 s (plus the viewfinder's seconds); its own limit is 5 s + those
AIM_S = 3  # the viewfinder on the body before a photo, by default: 3, 2, 1 (a tap takes it at once)
COUNTDOWN_RANGE = (0, 5)
STATUS_EVERY_S = 30.0  # how often the Pi asks the body whether it has a camera
KEY_NAME = "camera_key"  # in the SecretStore


class CameraError(Exception):
    """Why there is no picture: kind is privacy | none | busy | offline | locked | failed."""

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
    "locked": {
        "en": "My camera is locked. I'm still setting it up, try again in a moment.",
        "de": "Meine Kamera ist gesperrt. Ich richte sie noch ein, versuch es gleich noch einmal.",
    },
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


def _get(url: str, timeout: float, key: str | None = None) -> tuple[int, bytes]:
    """Blocking GET (for asyncio.to_thread): the status code and the body; (0, b"") offline.
    HTTPS with the robot's CA and the Pi's cookie for a paired body (stackchan/device_web.py)."""
    return device_web.get(url, timeout, {"X-Camera-Key": key} if key else None)


class BodyCamera:
    """A device's camera: the body's (default) or the head's (role=Role.HEAD)."""

    def __init__(
        self,
        server: Any,
        settings_path: Path | None = None,
        port: int = 80,
        secret_store: Any = None,
        role: Role = Role.BODY,
    ) -> None:
        self._server = server
        self.role = role
        self.name = "head" if role is Role.HEAD else "body"
        self._port = port
        self._path = settings_path
        self._secrets = secret_store  # SecretStore: the camera key (None: a key for this run only)
        self._run_key: str | None = None
        self._tasks: set[asyncio.Task[None]] = set()
        self.sensor: str | None = None  # what the body reports ("none": no camera); None: not known yet
        self.sizes: list[str] = []  # the body's photo resolutions ("1920x1080", "1280x720")
        self.size: str | None = None  # the one in use
        self.countdown = AIM_S  # the viewfinder's seconds before a photo (0: none); saved on the Pi
        self._checked = 0.0
        self.pictures = 0
        self._load()

    @property
    def key(self) -> str:
        """The camera key, made once and kept (32 hex digits)."""
        if self._secrets is None:
            self._run_key = self._run_key or secrets.token_hex(16)
            return self._run_key
        key = self._secrets.get(KEY_NAME)
        if not (isinstance(key, str) and len(key) == 32):
            key = secrets.token_hex(16)
            self._secrets.set(KEY_NAME, key)
            log.info("camera: a new camera key made (kept on the Pi only)")
        return key

    async def send_key(self) -> None:
        """Give the device the key (on every session); a failure is logged, the camera stays locked."""
        try:
            reply = await self._server.request(MsgType.CAMERA_KEY, to=self.role, key=self.key)
        except Exception as exc:
            log.warning("camera: the %s did not take the camera key (%s)", self.name, exc)
            return
        if reply.get("ok") is False or reply.get("accepted") is False:
            log.warning("camera: the %s refused the camera key (%s)", self.name, reply.get("error"))
        else:
            self._checked = 0.0  # look at the camera again now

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
        code, _ = await asyncio.to_thread(_get, f"{base}/api/camera/size?set={size}", 3.0, self.key)
        if code == 401:
            return "the camera is locked (the body has no camera key yet)"
        if code != 200:
            return f"the body refused {size} (HTTP {code})"
        self.size = size
        return f"photos at {size}" + (
            " (sharper text, about twice the Claude tokens)" if size == "1920x1080" else ""
        )

    def _base(self) -> str | None:
        session = self._server.session(self.role)
        if session is None or not session.peer:
            return None
        return device_web.base(session, self._port)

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

    def live_target(self) -> tuple[str, int, str, ssl.SSLContext | None] | None:
        """(host, port, key, TLS) of the body's live view (MJPEG), for the Pi's relay; None: no camera."""
        session = self._server.session(self.role)
        where = device_web.target(session, self._port)
        if where is None or not self.available:
            return None
        host, port, tls = where
        return host, port, self.key, tls

    async def snapshot(self, aim_s: int = 0) -> Attachment:
        """A picture from the body camera; with aim_s, after that many seconds of the viewfinder."""
        base = self._base()
        if base is None:
            raise CameraError("offline", f"the {self.name} is not connected")
        aim_s = max(0, min(5, aim_s)) if self.role is Role.BODY else 0  # the head has no viewfinder
        url = f"{base}/api/camera.jpg" + (f"?aim={aim_s}" if aim_s else "")
        code, body = await asyncio.to_thread(_get, url, TIMEOUT_S + aim_s, self.key)
        if code == 200 and body.startswith(b"\xff\xd8"):
            self.pictures += 1
            log.info("camera (%s): a picture (%d KB)", self.name, len(body) // 1024)
            return picture(body)
        if code == 403:
            raise CameraError("privacy", "privacy is on: the camera takes no pictures")
        if code == 401:
            task = asyncio.get_running_loop().create_task(self.send_key())
            self._tasks.add(task)
            task.add_done_callback(self._tasks.discard)
            raise CameraError("locked", f"the {self.name} has no camera key (yet); it is being sent again")
        if code in (404, 503):
            await self.refresh(force=True)
            kind = "none" if self.sensor == "none" or code == 404 else "busy"
            raise CameraError(
                kind, f"the {self.name} has no camera" if kind == "none" else "the camera is busy"
            )
        if code == 0:
            raise CameraError("offline", f"the {self.name} did not answer")
        raise CameraError("failed", f"the picture failed (HTTP {code})")
