"""Who the robot talks with, where it is, and what it was asked to remember (M6, T1).

Entered on the control panel's *Profile* card; notes also by voice ("remember that ...",
"forget ..."). Kept on the Pi in ``state/profile.json`` (git-ignored); it goes to Anthropic
only as part of what Claude is told in the ``claude`` reply mode.

Places: each has a name and a city, and may be tied to the network the Pi is on (the first
three parts of its address, e.g. "192.168.178"), so the robot knows it is at home or in the
hospital without being told. A place with no network is used when no network matches.
"""

from __future__ import annotations

import contextlib
import json
import re
import socket
import time
import uuid
from collections.abc import Callable
from pathlib import Path
from typing import Any

MAX_NOTES = 100
MAX_NOTE = 300  # characters per note
MAX_FIELD = 600  # characters for name, languages, "things to know"
MAX_PLACES = 8
FIELDS = ("name", "languages", "about")
_STOP = {
    "the", "a", "an", "that", "this", "is", "are", "my", "i", "to", "of", "and", "in", "on", "at", "for",
    "der", "die", "das", "dass", "ist", "sind", "mein", "meine", "ich", "zu", "und", "im", "am", "ein",
    "eine", "es", "you", "du", "it", "about", "with", "mit", "dem", "den", "von", "me", "mir",
}  # fmt: skip


def current_network() -> str | None:
    """The first three parts of the Pi's own address on its default route (nothing is sent)."""
    with contextlib.suppress(OSError), socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.connect(("192.0.2.1", 9))  # a documentation address: only picks the route
        ip = s.getsockname()[0]
        if not ip.startswith("127."):
            return ".".join(ip.split(".")[:3])
    return None


def meaningful_words(text: str) -> set[str]:
    return {w for w in re.sub(r"[^\w\s]", " ", text.lower()).split() if w not in _STOP}


def _clean(text: Any, limit: int) -> str:
    return " ".join(str(text or "").split())[:limit]


class Profile:
    def __init__(self, path: Path, network: Callable[[], str | None] = current_network) -> None:
        self._path = path
        self._network = network
        self.name = ""
        self.languages = ""
        self.about = ""
        self.places: list[dict[str, Any]] = []  # {id, name, city, network|None}
        self.notes: list[dict[str, Any]] = []  # {id, text, when}
        with contextlib.suppress(OSError, ValueError, TypeError, AttributeError):
            data = json.loads(path.read_text())
            for f in FIELDS:
                setattr(self, f, _clean(data.get(f), MAX_FIELD))
            self.places = [p for p in data.get("places", []) if isinstance(p, dict) and p.get("id")]
            self.notes = [n for n in data.get("notes", []) if isinstance(n, dict) and n.get("text")]

    def _save(self) -> None:
        self._path.parent.mkdir(parents=True, exist_ok=True)
        data = {f: getattr(self, f) for f in FIELDS} | {"places": self.places, "notes": self.notes}
        tmp = self._path.with_suffix(".tmp")
        tmp.write_text(json.dumps(data, ensure_ascii=False, indent=1))
        tmp.replace(self._path)

    # ------------------------------------------------------------------ fields
    def set_field(self, field: str, value: str) -> str:
        if field not in FIELDS:
            return f"refused: the field is one of {', '.join(FIELDS)}"
        setattr(self, field, _clean(value, MAX_FIELD))
        self._save()
        return f"profile {field} saved" if getattr(self, field) else f"profile {field} cleared"

    # ------------------------------------------------------------------ places
    def network(self) -> str | None:
        return self._network()

    def here(self) -> dict[str, Any] | None:
        """The place the robot is at: the one tied to this network, else the one with no network."""
        net = self.network()
        for p in self.places:
            if net and p.get("network") == net:
                return p
        return next((p for p in self.places if not p.get("network")), None)

    def set_place(self, name: str, city: str, place_id: str | None = None) -> str:
        name, city = _clean(name, 40), _clean(city, 80)
        if not name or not city:
            return "refused: a place needs a name and a city"
        place = next((p for p in self.places if p["id"] == place_id), None) if place_id else None
        if place is None:
            place = next((p for p in self.places if p["name"].lower() == name.lower()), None)
        if place is None:
            if len(self.places) >= MAX_PLACES:
                return f"refused: at most {MAX_PLACES} places"
            place = {"id": uuid.uuid4().hex[:8], "network": None}
            self.places.append(place)
        place.update(name=name, city=city)
        self._save()
        return f"place {name}: {city}"

    def place_here(self, place_id: str) -> str:
        """Tie a place to the network the Pi is on now (and untie any other place from it)."""
        place = next((p for p in self.places if p["id"] == place_id), None)
        if place is None:
            return "refused: no such place"
        net = self.network()
        if net is None:
            return "refused: the Pi is on no network right now"
        for p in self.places:
            if p.get("network") == net:
                p["network"] = None
        place["network"] = net
        self._save()
        return f"{place['name']} is where the robot is on this network"

    def remove_place(self, place_id: str) -> str:
        before = len(self.places)
        self.places = [p for p in self.places if p["id"] != place_id]
        if len(self.places) == before:
            return "refused: no such place"
        self._save()
        return "place removed"

    # ------------------------------------------------------------------ notes
    def add_note(self, text: str) -> str:
        text = _clean(text, MAX_NOTE).rstrip(".!")
        if not text:
            return "refused: an empty note"
        if any(n["text"].lower() == text.lower() for n in self.notes):
            return "already noted"
        if len(self.notes) >= MAX_NOTES:
            return f"refused: at most {MAX_NOTES} notes (remove some on the panel)"
        self.notes.append({"id": uuid.uuid4().hex[:8], "text": text, "when": time.strftime("%Y-%m-%d")})
        self._save()
        return f"noted: {text}"

    def remove_note(self, note_id: str) -> str:
        before = len(self.notes)
        self.notes = [n for n in self.notes if n["id"] != note_id]
        if len(self.notes) == before:
            return "refused: no such note"
        self._save()
        return "note removed"

    def edit_note(self, note_id: str, text: str) -> str:
        note = next((n for n in self.notes if n["id"] == note_id), None)
        text = _clean(text, MAX_NOTE)
        if note is None or not text:
            return "refused: no such note" if note is None else "refused: an empty note"
        note["text"] = text
        self._save()
        return "note saved"

    def forget_matching(self, text: str) -> dict[str, Any] | None:
        """Remove the note that best matches what was said ("forget that I like tea"), if any
        shares at least half of its meaningful words with it."""
        said = meaningful_words(text)
        best, score = None, 0.0
        for n in self.notes:
            words = meaningful_words(n["text"])
            if words and said:
                s = len(words & said) / min(len(words), len(said))
                if s > score:
                    best, score = n, s
        if best is None or score < 0.5:
            return None
        self.notes.remove(best)
        self._save()
        return best

    # ------------------------------------------------------------------ for Claude and the panel
    def prompt(self) -> str:
        """What Claude is told about the person and the place (empty if nothing is set)."""
        lines: list[str] = []
        if self.name:
            lines.append(f"- Name: {self.name}")
        if self.languages:
            lines.append(f"- Languages: {self.languages}")
        if self.about:
            lines.append(f"- Things to know: {self.about}")
        place = self.here()
        if place:
            lines.append(f"- The robot is now at: {place['name']}, in {place['city']}")
        out = ["About the person you live with (from the robot's settings):", *lines] if lines else []
        if self.notes:
            out += ["", "Notes they asked you to remember (oldest first):"]
            out += [f"- {n['text']}" for n in self.notes]
        return "\n".join(out)

    def status(self) -> dict[str, Any]:
        here = self.here()
        return {
            "name": self.name,
            "languages": self.languages,
            "about": self.about,
            "network": self.network(),
            "here": here["id"] if here else None,
            "places": self.places,
            "notes": self.notes,
        }

    def describe(self) -> str:
        here = self.here()
        where = f"{here['name']} ({here['city']})" if here else "unknown place"
        return (
            f"Profile: {self.name or 'no name'}, at {where} (network {self.network() or 'none'}), "
            f"{len(self.notes)} notes"
        )
