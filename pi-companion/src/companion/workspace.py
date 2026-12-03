"""The workspace (M6, T5): the robot's current conversation with Claude, as the panel shows it.

ClaudeChat writes each turn here: the question (spoken or typed on the workspace page, with its
pictures) and the answer as it is written. The panel's Workspace page shows it live and can add
typed messages and pictures to the same conversation. It lives in memory only and is cleared
with the conversation (ten quiet minutes, "New conversation"); the archive keeps the answers.

Listeners get events (JSON-ready dicts): ``reset`` (all turns), ``add`` (a turn), ``delta``
(text added to an answer) and ``done`` (an answer finished).
"""

from __future__ import annotations

import base64
import binascii
import contextlib
import io
import itertools
import logging
import re
import time
import zipfile
from collections.abc import Callable
from dataclasses import dataclass
from typing import Any
from xml.etree import ElementTree

log = logging.getLogger(__name__)

MAX_IMAGES = 4  # per message
MAX_IMAGE_BYTES = 4_000_000  # each, decoded (the page shrinks pictures to ~1600 px first)
MAX_TEXT = 60_000  # characters per typed message (a long pasted text)
IMAGE_TYPES = ("image/jpeg", "image/png", "image/webp", "image/gif")
MAX_FILES = 3  # documents per message
MAX_FILE_BYTES = 8_000_000  # each (a PDF is read by Claude page by page: text and the page as a picture)
MAX_TOTAL_BYTES = 15_000_000  # all of one message (Anthropic takes at most 32 MB per request, as base64)
MAX_DOC_TEXT = 400_000  # characters taken from a Word or text file
DOCX = "application/vnd.openxmlformats-officedocument.wordprocessingml.document"
TEXT_TYPES = {"text/plain", "text/markdown", "text/csv"}
FILE_TYPES = {"application/pdf": ".pdf", DOCX: ".docx", "text/plain": ".txt", "text/markdown": ".md",
              "text/csv": ".csv"}  # fmt: skip
_W = "{http://schemas.openxmlformats.org/wordprocessingml/2006/main}"
THUMB_PX = 320
MAX_TURNS = 200  # kept for the page (the conversation itself is shorter)

Listener = Callable[[dict[str, Any]], None]

# Common short words, to tell German from English in typed text (the voice gets it from Whisper).
_DE = set(
    "der die das und ist nicht ich du wie was wer wo warum ein eine einen mit auf für fuer von zu den dem "
    "es sie wir ihr bitte danke heute morgen wetter kannst können koennen ist's mir mich dir dich uns "
    "oder aber auch noch schon sehr gut ja nein im am vom zum zur bei nach über ueber".split()
)
_EN = set(
    "the and is not i you how what who where why a an with on for of to it they we please thanks today "
    "tomorrow weather can could me my your our or but also still very good yes no in at from by after "
    "about this that are do does".split()
)


def guess_lang(text: str) -> str:
    """'de' or 'en' for typed text (German if it has more common German words)."""
    words = re.findall(r"[a-zäöüß']+", text.lower())[:200]
    de = sum(w in _DE for w in words) + 2 * bool(re.search(r"[äöüß]", text.lower()))
    en = sum(w in _EN for w in words)
    return "de" if de > en else "en"


@dataclass
class Attachment:
    """A picture or a document sent with a workspace message: the file as sent, and what Claude gets."""

    name: str
    media_type: str
    data: bytes
    block: dict[str, Any]  # the API content block (image or document)

    @property
    def is_image(self) -> bool:
        return self.block["type"] == "image"


def _decode(data: Any, what: str, limit: int) -> bytes:
    if not isinstance(data, str):
        raise ValueError(f"{what}: unreadable")
    try:
        raw = base64.b64decode(data, validate=True)
    except (binascii.Error, ValueError) as exc:
        raise ValueError(f"{what}: unreadable") from exc
    if len(raw) > limit:
        raise ValueError(f"{what} is larger than {limit // 1_000_000} MB")
    return raw


def docx_text(raw: bytes) -> str:
    """The text of a Word file (.docx): its paragraphs, tables cell by cell; no layout, no pictures."""
    try:
        with zipfile.ZipFile(io.BytesIO(raw)) as z:
            info = z.getinfo("word/document.xml")
            if info.file_size > 60_000_000:
                raise ValueError("the Word file is too large inside")
            root = ElementTree.fromstring(z.read(info))
    except (zipfile.BadZipFile, KeyError, ElementTree.ParseError) as exc:
        raise ValueError("not a Word file (.docx) this can read") from exc
    paras = []
    for p in root.iter(f"{_W}p"):
        parts = []
        for el in p.iter():
            if el.tag == f"{_W}t" and el.text:
                parts.append(el.text)
            elif el.tag == f"{_W}tab":
                parts.append("\t")
            elif el.tag in (f"{_W}br", f"{_W}cr"):
                parts.append("\n")
        paras.append("".join(parts))
    return "\n".join(paras).strip()


def check_attachments(images: Any, files: Any = None) -> list[Attachment]:
    """Pictures and documents from the page, checked, as Attachments; raises ValueError with a reason."""
    images, files = images or [], files or []
    if not isinstance(images, list) or not isinstance(files, list):
        raise ValueError("attachments: expected lists")
    if len(images) > MAX_IMAGES:
        raise ValueError(f"at most {MAX_IMAGES} pictures per message")
    if len(files) > MAX_FILES:
        raise ValueError(f"at most {MAX_FILES} documents per message")
    out = []
    for n, img in enumerate(images, 1):
        if not isinstance(img, dict) or img.get("media_type") not in IMAGE_TYPES:
            raise ValueError("pictures: JPEG, PNG, WebP or GIF only")
        kind = img["media_type"]
        raw = _decode(img.get("data"), "a picture", MAX_IMAGE_BYTES)
        block = {"type": "image", "source": {"type": "base64", "media_type": kind, "data": img["data"]}}
        out.append(Attachment(f"picture {n}", kind, raw, block))
    for f in files:
        if not isinstance(f, dict):
            raise ValueError("documents: unreadable")
        name = re.sub(r"[\x00-\x1f/\\]", "_", str(f.get("name") or "document"))[:120]
        kind = _file_type(name, str(f.get("media_type") or ""))
        raw = _decode(f.get("data"), name, MAX_FILE_BYTES)
        if kind == "application/pdf":
            if not raw.startswith(b"%PDF"):
                raise ValueError(f"{name}: not a PDF")
            source = {"type": "base64", "media_type": kind, "data": f["data"]}
        else:
            text = docx_text(raw) if kind == DOCX else raw.decode("utf-8", errors="replace")
            if not text.strip():
                raise ValueError(f"{name}: no text found")
            source = {"type": "text", "media_type": "text/plain", "data": text[:MAX_DOC_TEXT]}
        out.append(Attachment(name, kind, raw, {"type": "document", "source": source, "title": name}))
    if sum(len(a.data) for a in out) > MAX_TOTAL_BYTES:
        raise ValueError(f"together larger than {MAX_TOTAL_BYTES // 1_000_000} MB")
    return out


def _file_type(name: str, given: str) -> str:
    if given in FILE_TYPES:
        return given
    ext = name.lower().rsplit(".", 1)[-1] if "." in name else ""
    for kind, e in FILE_TYPES.items():
        if e == f".{ext}":
            return kind
    raise ValueError(f"{name}: PDF, Word (.docx) or text files only")


def describe(attachments: list[Attachment]) -> str:
    """What came with a question, for the archive's text: "[1 picture, report.pdf]"."""
    pics = sum(a.is_image for a in attachments)
    parts = [f"{pics} picture{'s' * (pics > 1)}"] if pics else []
    parts += [a.name for a in attachments if not a.is_image]
    return f"[{', '.join(parts)}]" if parts else ""


def thumbnail(data: bytes) -> str | None:
    """A small JPEG of a picture as a data URL, for the page (None if Pillow cannot read it)."""
    try:
        from PIL import Image

        with Image.open(io.BytesIO(data)) as im:
            im.thumbnail((THUMB_PX, THUMB_PX))
            buf = io.BytesIO()
            im.convert("RGB").save(buf, "JPEG", quality=80)
        return "data:image/jpeg;base64," + base64.b64encode(buf.getvalue()).decode()
    except Exception:
        return None


class ConversationLog:
    def __init__(self) -> None:
        self.turns: list[dict[str, Any]] = []
        self._ids = itertools.count(1)
        self.conv = 1
        self._listeners: list[Listener] = []

    def listen(self, fn: Listener) -> Callable[[], None]:
        """Call fn with each event; returns a function that stops it."""
        self._listeners.append(fn)
        return lambda: self._listeners.remove(fn) if fn in self._listeners else None

    def _emit(self, event: dict[str, Any]) -> None:
        for fn in list(self._listeners):
            with contextlib.suppress(Exception):
                fn(event)

    def snapshot(self) -> dict[str, Any]:
        return {"op": "reset", "conv": self.conv, "turns": self.turns}

    def reset(self) -> None:
        if not self.turns:
            return
        self.turns = []
        self.conv += 1
        self._emit(self.snapshot())

    def _add(self, turn: dict[str, Any]) -> int:
        turn = {"id": next(self._ids), "when": time.strftime("%H:%M"), **turn}
        self.turns.append(turn)
        del self.turns[:-MAX_TURNS]
        self._emit({"op": "add", "conv": self.conv, "turn": turn})
        return turn["id"]

    def question(self, text: str, source: str, attachments: list[Attachment] | None = None) -> int:
        attachments = attachments or []
        thumbs = [t for t in (thumbnail(a.data) for a in attachments if a.is_image) if t]
        files = [a.name for a in attachments if not a.is_image]
        return self._add({"role": "user", "text": text, "source": source, "images": thumbs, "files": files})

    def answer(self, model: str) -> int:
        return self._add({"role": "assistant", "text": "", "model": model, "busy": True})

    def delta(self, turn_id: int, text: str) -> None:
        turn = self._find(turn_id)
        if turn is None or not text:
            return
        turn["text"] += text
        self._emit({"op": "delta", "conv": self.conv, "id": turn_id, "text": text})

    def done(self, turn_id: int, **info: Any) -> None:
        """An answer ended: info is model, cost, sources, interrupted, error."""
        turn = self._find(turn_id)
        if turn is None:
            return
        turn.update(info, busy=False)
        self._emit({"op": "done", "conv": self.conv, "id": turn_id, **info})

    def _find(self, turn_id: int) -> dict[str, Any] | None:
        return next((t for t in reversed(self.turns) if t["id"] == turn_id), None)
