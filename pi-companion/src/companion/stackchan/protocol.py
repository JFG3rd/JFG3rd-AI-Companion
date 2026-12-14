"""Pi <-> device WebSocket protocol, version 1 (see PROTOCOL.md).

Devices: the StackChan head and the ESP32-P4 body display (see ``Role``).

Compatibility rules (every endpoint):
* unknown fields are ignored;
* unknown message types are ignored, never an error or a disconnect;
* ``request_id`` is optional and only used where a reply must be correlated.
"""

from __future__ import annotations

import itertools
import json
import math
import re
import time
from dataclasses import dataclass
from enum import StrEnum
from typing import Any

PROTOCOL_VERSION = 1
PROTOCOL_MIN = 1
PROTOCOL_MAX = 1

# Firmware drops inbound frames of this size or larger (WebSocketBridge: length >= kMaxMessage).
MAX_MESSAGE_BYTES = 1023


class Role(StrEnum):
    """What a connected device embodies. Sent in `hello`; a missing role means HEAD."""

    HEAD = "head"  # StackChan: face, gaze, head motion, radar
    BODY = "body"  # ESP32-P4 body display: body animation, info cards, keycaps


class MsgType(StrEnum):
    # device -> Pi
    HELLO = "hello"
    ACK = "ack"
    # head -> Pi
    PRESENCE = "presence"
    STATE = "state"
    DIAG = "diag"
    # body -> Pi
    BODY_STATE = "body_state"
    TOUCH = "touch"
    BUTTON = "button"
    PRIVACY = "privacy"
    CARD_ACTION = "card_action"
    # Pi -> head
    HELLO_ACK = "hello_ack"
    LOOK = "look"
    HEAD = "head"
    AUTO = "auto"
    SELFTEST = "selftest"
    GET_DIAG = "get_diag"
    FACE_STYLE = "face_style"
    BODY_STYLE = "body_style"
    RADAR_CAL = "radar_cal"
    TRACK = "track"
    STILL = "still"  # hold still: no head motion at all (2026-12-07)
    MOUTH = "mouth"
    FACE = "face"  # eye contact: a face the Pi found in the head camera (no ack)
    # Pi -> body
    DISPLAY_SHOW = "display_show"
    DISPLAY_CLEAR = "display_clear"
    RADAR_VIEW = "radar_view"  # marks on the live radar plot beside a "radar" card
    LISTEN_STATE = "listen_state"  # what the listening is doing, for the body's status bar
    TOP_TOUCH = "top_touch"  # the sensitivity of the touch sensor on top of the head (1..16)
    CAPTION = "caption"  # captions under the body figure: what the robot says and what it heard
    COST = "cost"  # what Claude has cost, for the body's status bar
    STATUS_BAR = "status_bar"  # what the body's status bar shows, and the local time zone
    CAMERA_KEY = "camera_key"  # the key the body's camera routes require (acked; never logged)
    # Pi -> paired head and body (M1.4; only over the TLS link, never logged)
    CERT = "cert"  # the robot CA or the device's own certificate (base64 DER)
    AUTH_CONFIG = "auth_config"  # the login: password hash, signing key, the three page addresses
    # Pi -> every embodiment device (broadcast)
    EMOTION = "emotion"
    GESTURE = "gesture"
    # both directions
    PING = "ping"
    PONG = "pong"
    # reserved for later milestones (documented, not sent yet)
    SPEECH = "speech"


EMOTIONS = ("neutral", "happy", "sad", "surprised", "curious", "thinking", "sleepy", "excited", "angry")
GESTURES = (
    "tantrum",  # head: shakes, then looks up at the ceiling; body: the huff
    "thinking",  # head: turns ~15 degrees toward the thinking eyes (up, robot's left), then back
    "nod",  # head: two small dips ("yes")
    "shake",  # head: a calm turn to each side ("no")
    # M7 (2026-12-07), the head only (the body has not got these names until its next update):
    "tilt",  # head: a slow small turn to one side and up, held ("hm?"; played by `curious` too)
    "recoil",  # head: a quick pull back and up (startled; played by `surprised` too)
    "lean_in",  # head: a slow dip toward the person, held (interest, sympathy)
    "look_away",  # head: looks aside a moment, then back (a thought forming; at the start of speech)
)
# The names the body knows: it plays the tantrum, and since 2026-12-11 its part of nod, shake, tilt,
# recoil and lean_in (look_away is the head's alone).
BODY_GESTURES = ("tantrum", "thinking", "nod", "shake", "tilt", "recoil", "lean_in")


def gesture_roles(name: str) -> tuple[Role, ...] | None:
    """Who gets a gesture: everyone, or the head only for a name the body does not know."""
    return None if name in BODY_GESTURES else (Role.HEAD,)


CARD_KINDS = ("text", "prompt")  # reserved: weather, image, diagram
CARD_MAX_ACTIONS = 3
CARD_ACTION_LABEL_MAX_BYTES = 24
_ACTION_ID = re.compile(r"^[a-z0-9_]{1,23}$")
RADAR_CAL_AIM_MAX_DEG = 45.0
RADAR_CAL_MM_MAX = 2000
CARD_ID_MAX = 23
CARD_TITLE_MAX_BYTES = 48
CARD_TEXT_MAX_BYTES = 480
CARD_TTL_MAX_S = 3600


class ProtocolError(ValueError):
    pass


def decode(raw: str | bytes) -> dict[str, Any]:
    """Parse one message. Raises ProtocolError only for non-JSON or a missing type."""
    try:
        msg = json.loads(raw)
    except (json.JSONDecodeError, UnicodeDecodeError) as exc:
        raise ProtocolError(f"malformed JSON: {exc}") from exc
    if not isinstance(msg, dict):
        raise ProtocolError("message is not a JSON object")
    if not isinstance(msg.get("type"), str):
        raise ProtocolError("message has no string 'type'")
    return msg


def negotiate(peer_min: int, peer_max: int) -> int | None:
    """Highest protocol version both sides speak, or None."""
    version = min(PROTOCOL_MAX, peer_max)
    return version if version >= max(PROTOCOL_MIN, peer_min) else None


def role_from_hello(msg: dict[str, Any]) -> Role:
    """Role announced in `hello`. Missing means HEAD (StackChan firmware before roles existed)."""
    value = msg.get("role")
    if value is None:
        return Role.HEAD
    try:
        return Role(value)
    except ValueError:
        raise ProtocolError(f"unknown role {value!r}") from None


def _finite(value: float, name: str) -> float:
    value = float(value)
    if not math.isfinite(value):
        raise ValueError(f"{name} must be finite")
    return value


def _clamp(value: float, lo: float, hi: float) -> float:
    return max(lo, min(hi, value))


def look_fields(x: float, y: float) -> dict[str, float]:
    """Gaze/attention target. x: -1 left .. +1 right, y: -1 down .. +1 up. Not a servo angle."""
    return {
        "x": round(_clamp(_finite(x, "x"), -1.0, 1.0), 3),
        "y": round(_clamp(_finite(y, "y"), -1.0, 1.0), 3),
    }


def head_fields(yaw_deg: float, pitch_deg: float, speed: float = 0.5) -> dict[str, float]:
    """Explicit head pose for diagnostics / calibration / override. +yaw = robot's right, +pitch = up."""
    return {
        "yaw_deg": round(_finite(yaw_deg, "yaw_deg"), 2),
        "pitch_deg": round(_finite(pitch_deg, "pitch_deg"), 2),
        "speed": round(_clamp(_finite(speed, "speed"), 0.0, 1.0), 3),
    }


def emotion_fields(
    name: str,
    intensity: float = 0.7,
    valence: float | None = None,
    arousal: float | None = None,
) -> dict[str, Any]:
    """Semantic emotion for every embodiment device. Each device renders it its own way."""
    name = str(name).lower()
    if name not in EMOTIONS:
        raise ValueError(f"emotion must be one of {', '.join(EMOTIONS)}")
    fields: dict[str, Any] = {
        "name": name,
        "intensity": round(_clamp(_finite(intensity, "intensity"), 0.0, 1.0), 3),
    }
    if valence is not None:
        fields["valence"] = round(_clamp(_finite(valence, "valence"), -1.0, 1.0), 3)
    if arousal is not None:
        fields["arousal"] = round(_clamp(_finite(arousal, "arousal"), 0.0, 1.0), 3)
    return fields


def gesture_fields(name: str, intensity: float = 1.0) -> dict[str, Any]:
    """An expressive movement for every embodiment device; each plays its own part."""
    name = str(name).lower()
    if name not in GESTURES:
        raise ValueError(f"gesture must be one of {', '.join(GESTURES)}")
    return {"name": name, "intensity": round(_clamp(_finite(intensity, "intensity"), 0.0, 1.0), 3)}


# face: the skin (the whole screen with shape "full"; the body's hands and neck follow it);
# background: around a shaped face; features: brows, nose and mouth.
FACE_COLORS = ("face", "background", "eyes", "pupils", "features", "hair_color", "lips", "shell", "accent")
FACE_CHOICES = {
    "shape": ("full", "oval", "round", "square", "helmet"),
    "hair": ("none", "short", "bangs", "long", "bun", "spiky"),
    "nose": ("none", "button", "dot", "triangle", "round", "natural"),
}
FACE_SWITCHES = ("brows", "lashes")
BODY_CHOICES = {
    "figure": ("neutral", "masculine", "feminine", "robot", "modern"),
    "outfit": ("pants", "skirt", "dress"),
    # The top with pants or a skirt (2026-12-14): plain, buttoned long/short sleeves, shirt and tie,
    # turtleneck, T-shirt. A dress and the robots have none.
    "shirt": ("plain", "longsleeve", "shortsleeve", "tie", "turtleneck", "tshirt"),
}
BODY_COLORS = ("top", "bottom")
NOSE_SIZE = (50, 250)  # face_style nose_size, % of the standard nose (2026-12-12)
_HEX_COLOR = re.compile(r"^#[0-9A-Fa-f]{6}$")


def face_style_fields(reset: bool = False, **changes: Any) -> dict[str, Any]:
    """How the face looks. Colours are "#RRGGBB"; shape/hair/nose are names; brows is a boolean.

    Only the given fields change on the head (it keeps the rest); reset=True goes
    back to the defaults first.
    """
    fields: dict[str, Any] = {}
    for key, value in changes.items():
        if key in FACE_COLORS:
            if not isinstance(value, str) or not _HEX_COLOR.match(value):
                raise ValueError(f"{key} must be a colour like #F2C9A0")
            fields[key] = value.upper()
        elif key in FACE_CHOICES:
            if value not in FACE_CHOICES[key]:
                raise ValueError(f"{key} must be one of {', '.join(FACE_CHOICES[key])}")
            fields[key] = value
        elif key in FACE_SWITCHES:
            if not isinstance(value, bool):
                raise ValueError(f"{key} must be on or off")
            fields[key] = value
        elif key in ("size", "width", "height"):
            pct = round(float(value))
            if not 60 <= pct <= 100:
                raise ValueError(f"{key} must be 60..100 (%)")
            fields[key] = pct
        elif key == "nose_size":
            pct = round(float(value))
            if not NOSE_SIZE[0] <= pct <= NOSE_SIZE[1]:
                raise ValueError(f"nose size must be {NOSE_SIZE[0]}..{NOSE_SIZE[1]} (%)")
            fields[key] = pct
        else:
            raise ValueError(f"unknown face style field {key!r}")
    if reset:
        fields["reset"] = True
    if not fields:
        raise ValueError("nothing to change")
    return fields


BODY_SHIFT_MAX_MM = 40  # landscape: the body this far left of where a horizontal arm just fits (default 26)
# The figure's proportions in % of the standard shape (the panel's sliders, 2026-12-12): the body's own
# settings like shift, kept through a look reset. Name: (minimum, maximum).
BODY_SHAPE: dict[str, tuple[int, int]] = {
    "torso_length": (80, 120),
    "torso_width": (80, 120),
    "leg_length": (80, 120),
    "leg_width": (70, 130),
    "hip_width": (80, 130),
}


def body_style_fields(reset: bool = False, **changes: Any) -> dict[str, Any]:
    """The body display's figure, outfit and outfit colours ("#RRGGBB")."""
    fields: dict[str, Any] = {}
    for key, value in changes.items():
        if key in BODY_CHOICES:
            if value not in BODY_CHOICES[key]:
                raise ValueError(f"{key} must be one of {', '.join(BODY_CHOICES[key])}")
            fields[key] = value
        elif key in BODY_COLORS:
            if not isinstance(value, str) or not _HEX_COLOR.match(value):
                raise ValueError(f"{key} must be a colour like #1FA59A")
            fields[key] = value.upper()
        elif key == "scale":
            pct = round(float(value))
            if not 70 <= pct <= 110:
                raise ValueError("scale must be 70..110 (%)")
            fields[key] = pct
        elif key == "shift":
            mm = round(float(value))
            if not 0 <= mm <= BODY_SHIFT_MAX_MM:
                raise ValueError(f"shift must be 0..{BODY_SHIFT_MAX_MM} (mm)")
            fields[key] = mm
        elif key in BODY_SHAPE:
            lo, hi = BODY_SHAPE[key]
            pct = round(float(value))
            if not lo <= pct <= hi:
                raise ValueError(f"{key} must be {lo}..{hi} (%)")
            fields[key] = pct
        elif key == "heart":  # the heart on the chest shown or not (the body's own setting, 2026-12-14)
            if not isinstance(value, bool):
                raise ValueError("heart must be on or off")
            fields[key] = value
        else:
            raise ValueError(f"unknown body style field {key!r}")
    if reset:
        fields["reset"] = True
    if not fields:
        raise ValueError("nothing to change")
    return fields


def _check_bytes(value: str, limit: int, name: str) -> str:
    if len(value.encode("utf-8")) > limit:
        raise ValueError(f"{name} is longer than {limit} bytes (UTF-8)")
    return value


CAPTION_MAX_BYTES = 200
CAPTION_TTL_MAX_S = 60


CAPTION_STYLES = ("plain", "comic")


def caption_fields(text: str, who: str = "robot", ttl_s: int = 8, style: str = "plain") -> dict[str, Any]:
    """A caption under the body figure; "" clears it. A longer text is cut at a word with "..."."""
    if who not in ("robot", "you"):
        raise ValueError("who must be robot or you")
    if style not in CAPTION_STYLES:
        raise ValueError(f"style must be one of {', '.join(CAPTION_STYLES)}")
    text = " ".join(text.split())
    if len(text.encode()) > CAPTION_MAX_BYTES:
        cut = text.encode()[: CAPTION_MAX_BYTES - 3].decode(errors="ignore")
        text = (cut.rsplit(" ", 1)[0] if " " in cut else cut) + "..."
    return {"text": text, "who": who, "ttl_s": max(1, min(CAPTION_TTL_MAX_S, int(ttl_s))), "style": style}


COST_MAX_BYTES = 15
COST_LEVELS = ("ok", "near", "over")


def cost_fields(text: str, level: str = "ok") -> dict[str, Any]:
    """The cost on the body's status bar; "" hides it."""
    if level not in COST_LEVELS:
        raise ValueError(f"level must be one of {', '.join(COST_LEVELS)}")
    if len(text.encode()) > COST_MAX_BYTES:
        raise ValueError(f"the cost text is at most {COST_MAX_BYTES} bytes")
    return {"text": text, "level": level}


# The body's status bar layouts (the same order as the firmware's proto::StatusLayout).
STATUS_LAYOUTS = {
    "full": "Wi-Fi, network, address, Claude cost, Pi, ms, fps",
    "standard": "Wi-Fi, Claude cost, Pi, ms, fps",
    "simple": "Wi-Fi, Claude cost, Pi",
    "clock": "the time, Wi-Fi, Claude cost, Pi",
    "network": "Wi-Fi, network, address, signal, Pi, ms",
    "minimal": "only the voice mode",
}
_TZ_OK = re.compile(r"^[A-Za-z0-9+\-,./:<>]{1,47}$")


def status_bar_fields(layout: str | None = None, tz: str | None = None) -> dict[str, Any]:
    """What the body's status bar shows (a layout) and/or the local time zone (POSIX TZ)."""
    fields: dict[str, Any] = {}
    if layout is not None:
        if layout not in STATUS_LAYOUTS:
            raise ValueError(f"layout must be one of {', '.join(STATUS_LAYOUTS)}")
        fields["layout"] = layout
    if tz is not None:
        if not _TZ_OK.match(tz):
            raise ValueError("tz must be a POSIX TZ string")
        fields["tz"] = tz
    if not fields:
        raise ValueError("a layout or a time zone")
    return fields


def display_text_fields(
    text: str,
    title: str | None = None,
    ttl_s: int = 0,
    card_id: str | None = None,
) -> dict[str, Any]:
    """A text card for the body display. ttl_s 0 = show until cleared or replaced."""
    ttl = int(ttl_s)
    if not 0 <= ttl <= CARD_TTL_MAX_S:
        raise ValueError(f"ttl_s must be within 0..{CARD_TTL_MAX_S}")
    if card_id is not None and not 0 < len(card_id) <= CARD_ID_MAX:
        raise ValueError(f"card id must be 1..{CARD_ID_MAX} characters")
    return {
        "card": "text",
        "id": card_id,
        "title": None if title is None else _check_bytes(title, CARD_TITLE_MAX_BYTES, "title"),
        "text": _check_bytes(text, CARD_TEXT_MAX_BYTES, "text"),
        "ttl_s": ttl,
    }


_CARD_PATH = re.compile(r"^/card/[A-Za-z0-9_-]{8,40}$")


def image_card_fields(
    path: str, card_id: str | None = None, ttl_s: int = 0, title: str | None = None, full: bool = False
) -> dict[str, Any]:
    """A card the Pi drew (cards/store.py): the body fetches <path>?w=&h= at its card size (RGB565).
    The title is shown instead if it cannot be loaded."""
    if not _CARD_PATH.match(path):
        raise ValueError("path must be /card/<token>")
    if card_id is not None and not 0 < len(card_id) <= CARD_ID_MAX:
        raise ValueError(f"card id must be 1..{CARD_ID_MAX} characters")
    if not 0 <= int(ttl_s) <= CARD_TTL_MAX_S:
        raise ValueError(f"ttl_s must be within 0..{CARD_TTL_MAX_S}")
    fields: dict[str, Any] = {"card": "image", "path": path, "ttl_s": int(ttl_s), "full": bool(full)}
    if card_id is not None:
        fields["id"] = card_id
    if title is not None:
        fields["title"] = _check_bytes(title, CARD_TITLE_MAX_BYTES, "title")
    return fields


def prompt_card_fields(
    card_id: str,
    text: str,
    actions: list[tuple[str, str]],
    title: str | None = None,
) -> dict[str, Any]:
    """A prompt card: text plus 1..3 buttons (action id, label); a tap comes back as card_action."""
    if not 0 < len(card_id) <= CARD_ID_MAX:
        raise ValueError(f"card id must be 1..{CARD_ID_MAX} characters")
    if not 1 <= len(actions) <= CARD_MAX_ACTIONS:
        raise ValueError(f"a prompt needs 1..{CARD_MAX_ACTIONS} actions")
    buttons = []
    for action_id, label in actions:
        if not _ACTION_ID.match(action_id):
            raise ValueError(f"action id {action_id!r} must be [a-z0-9_], 1..23 characters")
        buttons.append({"id": action_id, "label": _check_bytes(label, CARD_ACTION_LABEL_MAX_BYTES, "label")})
    return {
        "card": "prompt",
        "id": card_id,
        "title": None if title is None else _check_bytes(title, CARD_TITLE_MAX_BYTES, "title"),
        "text": _check_bytes(text, CARD_TEXT_MAX_BYTES, "text"),
        "actions": buttons,
    }


FACE_RISE_MAX_MM = 1000
FACE_RISE_PRESETS = {"above": 350, "level": 0, "below": -350}  # people's faces vs the robot's eyes


def track_fields(enabled: bool | None = None, face_rise_mm: float | None = None) -> dict[str, Any]:
    """Follow people on/off, and where their faces are (mm above the robot's eyes; negative = below)."""
    fields: dict[str, Any] = {}
    if enabled is not None:
        fields["enabled"] = bool(enabled)
    if face_rise_mm is not None:
        mm = round(float(face_rise_mm))
        if abs(mm) > FACE_RISE_MAX_MM:
            raise ValueError(f"faces must be within ±{FACE_RISE_MAX_MM // 10} cm of the eyes")
        fields["face_rise_mm"] = mm
    if not fields:
        raise ValueError("nothing to change")
    return fields


def radar_cal_fields(reset: bool = False, **changes: Any) -> dict[str, Any]:
    """Radar mounting calibration for the head (see radar/calibration.py). Partial, like face_style."""
    fields: dict[str, Any] = {}
    for key, value in changes.items():
        if key == "x_sign":
            if value not in (1, -1):
                raise ValueError("x_sign must be 1 or -1")
            fields[key] = int(value)
        elif key == "aim_deg":
            aim = float(value)
            if not math.isfinite(aim) or abs(aim) > RADAR_CAL_AIM_MAX_DEG:
                raise ValueError(f"aim must be within ±{RADAR_CAL_AIM_MAX_DEG:.0f}°")
            fields[key] = round(aim, 1)
        elif key in ("offset_x_mm", "offset_y_mm", "height_mm"):
            mm = round(float(value))
            if abs(mm) > RADAR_CAL_MM_MAX:
                raise ValueError(f"{key} must be within ±{RADAR_CAL_MM_MAX} mm")
            fields[key] = mm
        else:
            raise ValueError(f"unknown radar_cal field {key!r}")
    if reset:
        fields["reset"] = True
    if not fields:
        raise ValueError("nothing to change")
    return fields


class Encoder:
    """Builds envelopes with a per-connection sequence number and a monotonic t_ms."""

    def __init__(self) -> None:
        self._seq = itertools.count(1)
        self._t0 = time.monotonic()

    def now_ms(self) -> int:
        return int((time.monotonic() - self._t0) * 1000)

    def encode(self, msg_type: str, **fields: Any) -> str:
        msg: dict[str, Any] = {"v": PROTOCOL_VERSION, "type": str(msg_type), "seq": next(self._seq)}
        msg["t_ms"] = self.now_ms()
        msg.update({k: v for k, v in fields.items() if v is not None})
        text = json.dumps(msg, separators=(",", ":"), ensure_ascii=False)
        if len(text.encode("utf-8")) > MAX_MESSAGE_BYTES:
            # The firmware would silently drop it; fail loudly on the Pi instead.
            raise ProtocolError(f"{msg_type} message exceeds {MAX_MESSAGE_BYTES} bytes")
        return text


@dataclass(frozen=True)
class Target:
    id: int
    x_mm: int
    y_mm: int
    speed_cm_s: int
    res_mm: int
    rx_mm: int | None = None  # raw sensor coordinates (for calibrating); None from older firmware
    ry_mm: int | None = None

    @property
    def raw(self) -> tuple[int, int]:
        """Raw sensor x/y; older firmware sends only x/y, which were raw then."""
        return (
            self.x_mm if self.rx_mm is None else self.rx_mm,
            self.y_mm if self.ry_mm is None else self.ry_mm,
        )

    @property
    def distance_mm(self) -> float:
        return math.hypot(self.x_mm, self.y_mm)


@dataclass(frozen=True)
class Presence:
    targets: int
    active_target: int
    provisional: bool
    list: tuple[Target, ...]
    t_ms: int
    calibrated: bool = False

    @property
    def active(self) -> Target | None:
        return next((t for t in self.list if t.id == self.active_target), None)

    @classmethod
    def from_msg(cls, msg: dict[str, Any]) -> Presence:
        items = tuple(
            Target(
                id=int(t.get("id", -1)),
                x_mm=int(t.get("x_mm", 0)),
                y_mm=int(t.get("y_mm", 0)),
                speed_cm_s=int(t.get("speed_cm_s", 0)),
                res_mm=int(t.get("res_mm", 0)),
                rx_mm=None if t.get("rx_mm") is None else int(t["rx_mm"]),
                ry_mm=None if t.get("ry_mm") is None else int(t["ry_mm"]),
            )
            for t in msg.get("list", [])
            if isinstance(t, dict)
        )
        return cls(
            targets=int(msg.get("targets", len(items))),
            active_target=int(msg.get("active_target", -1)),
            provisional=bool(msg.get("provisional", False)),
            list=items,
            t_ms=int(msg.get("t_ms", 0)),
            calibrated=bool(msg.get("calibrated", False)),
        )
