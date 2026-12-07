"""Emotion and gesture tags in Claude's answers (M6 slice C).

Claude puts a short tag before a sentence: an emotion (``[happy]``, ``[curious]``, optionally with a
strength, ``[sad 0.4]``) or a gesture (``[nod]``, ``[shake]``). The tags stay in Claude's own text (the
conversation), but nobody hears or reads them: they are taken out before Piper, the captions, the
workspace page and the archive. When the sentence after a tag starts to play, the robot shows it
(``emotion`` / ``gesture`` to the head and the body). Only known names are tags; anything else in
square brackets ("[1]", "[sic]") is left as it is.
"""

from __future__ import annotations

import re
from dataclasses import dataclass

from companion.stackchan.protocol import EMOTIONS

# The gestures Claude may use (the tantrum, thinking, tilt and recoil come with emotions; the look aside with
# speech).
TAG_GESTURES = ("nod", "shake", "lean_in")
EMOTION_INTENSITY = 0.7  # without a strength in the tag
_NAMES = "|".join(sorted((*EMOTIONS, *TAG_GESTURES), key=len, reverse=True))
TAG = re.compile(rf"\[\s*({_NAMES})(?:\s+(0(?:\.\d+)?|1(?:\.0+)?|\.\d+))?\s*\]", re.IGNORECASE)
_HOLD = 24  # an unfinished "[..." at the end of a piece is held back this long (a tag is shorter)


@dataclass(frozen=True)
class Tag:
    kind: str  # "emotion" or "gesture"
    name: str
    intensity: float


def _tag(m: re.Match[str]) -> Tag:
    name = m.group(1).lower()
    kind = "gesture" if name in TAG_GESTURES else "emotion"
    default = EMOTION_INTENSITY if kind == "emotion" else 1.0
    return Tag(kind, name, float(m.group(2)) if m.group(2) else default)


def split_tags(text: str) -> tuple[str, list[Tag]]:
    """The text without its tags (spaces tidied), and the tags in order."""
    tags = [_tag(m) for m in TAG.finditer(text)]
    if not tags:
        return text, []
    return _tidy(TAG.sub(" ", text)), tags


# An answer that starts like this nods or shakes its head even without a tag (Claude forgets them).
_YES = re.compile(
    r"^(?:yes|yeah|yep|right|correct|exactly|indeed|absolutely|that's right|that is right|"
    r"ja|jawohl|genau|richtig|stimmt|klar|natürlich|natuerlich)\b",
    re.IGNORECASE,
)
_NO = re.compile(r"^(?:no|nope|not quite|not really|nein|nee|nicht ganz|nicht wirklich)\b", re.IGNORECASE)


_OPENERS = " \"'(\u201e\u201c\u201d\u2018\u2019\u00ab\u00bb"  # spaces, quotes, brackets before the first word


def implied_gesture(sentence: str, tags: list[Tag]) -> Tag | None:
    """A nod for an answer that starts with yes ("Yes, ...", "Genau."), a shake for one that starts with
    no, when the sentence has no gesture tag of its own."""
    if any(t.kind == "gesture" for t in tags):
        return None
    start = sentence.lstrip(_OPENERS)
    if _YES.match(start):
        return Tag("gesture", "nod", 1.0)
    if _NO.match(start):
        return Tag("gesture", "shake", 1.0)
    return None


def strip_tags(text: str) -> str:
    return split_tags(text)[0]


def _tidy(text: str) -> str:
    text = re.sub(r"[ \t]{2,}", " ", text)
    text = re.sub(r" +([.,!?;:])", r"\1", text)
    return re.sub(r"(^|\n) +", r"\1", text).strip(" ")


class TagFilter:
    """Takes the tags out of a stream of text pieces (a tag may be split across pieces)."""

    def __init__(self) -> None:
        self._held = ""
        self._start = True
        self._space = False  # what was given out ends with a space

    def feed(self, piece: str) -> str:
        text = self._held + piece
        cut = text.rfind("[")
        if cut >= 0 and "]" not in text[cut:] and len(text) - cut < _HOLD:
            text, self._held = text[:cut], text[cut:]
        else:
            self._held = ""
        return self._clean(text)

    def flush(self) -> str:
        text, self._held = self._held, ""
        return self._clean(text)

    def _clean(self, text: str) -> str:
        if not TAG.search(text):
            out = text
        else:
            out = re.sub(r"[ \t]{2,}", " ", TAG.sub(" ", text))
            out = re.sub(r" +([.,!?;:])", r"\1", out)
        if self._start or self._space:  # no space before the first word, none twice across pieces
            out = out.lstrip(" ")
        if out:
            self._start = False
            self._space = out.endswith(" ")
        return out
