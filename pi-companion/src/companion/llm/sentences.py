"""Cut Claude's streamed answer into sentences, so each can be spoken as soon as it is complete
(M5/M6 slice B). A sentence ends at . ! ? … (also : ;) before a space or a line break; very short
pieces and abbreviations ("Dr.", "z. B.") are kept with what follows; a long run without an end is
cut at a comma so the voice never waits too long."""

from __future__ import annotations

import re
from collections.abc import AsyncIterator

MIN_CHARS = 12  # shorter "sentences" ("Okay.", "Hm.") wait for the next one
MAX_CHARS = 220  # without a sentence end by then: cut at the last comma or space
FIRST_COMMA_AT = 25  # the first piece may end at a comma after this many characters: speech starts sooner
_END = re.compile(r"[.!?…:;][\"'\u201d\u2019)\]]*(?=\s)|\n+")  # closing quotes and brackets may follow
_ABBREVIATIONS = {
    "dr", "mr", "mrs", "ms", "st", "vs", "etc", "no", "nr", "ca", "bzw", "usw", "z", "b", "d", "h", "u", "a",
    "evtl", "ggf", "inkl", "prof", "jr", "sr", "e", "g", "i",
}  # fmt: skip


def _cut(buffer: str) -> int:
    """Where the first complete sentence of at least MIN_CHARS ends (0 if none yet)."""
    for m in _END.finditer(buffer):
        end = m.end()
        if end < MIN_CHARS:
            continue
        if not m.group().startswith("\n"):
            following = buffer[end:].lstrip()
            if not following:
                break  # what comes next decides (a date like "3.5. um"): wait for more text
            if following[0].islower():
                continue  # a new sentence starts with a capital letter
        if m.group().startswith("."):
            word = re.search(r"(\w+)\.$", buffer[: m.start() + 1])
            if word and word.group(1).lower() in _ABBREVIATIONS:
                continue
        return end
    if len(buffer) > MAX_CHARS:
        comma = buffer.rfind(", ", 0, MAX_CHARS)
        space = buffer.rfind(" ", 0, MAX_CHARS)
        return (comma + 1) if comma > MIN_CHARS else (space if space > MIN_CHARS else MAX_CHARS)
    return 0


def _first_cut(buffer: str) -> int:
    """The first piece of an answer: its first sentence, or up to a comma once it is long enough."""
    end = _cut(buffer)
    comma = buffer.find(", ", FIRST_COMMA_AT)
    if comma > 0 and (end == 0 or comma + 1 < end):
        return comma + 1
    return end


async def sentences(pieces: AsyncIterator[str]) -> AsyncIterator[str]:
    """The sentences of a stream of text pieces, each as soon as it is complete; the rest at the end.
    The very first piece may end at a comma (a long first sentence would keep the voice waiting)."""
    buffer = ""
    first = True
    async for piece in pieces:
        buffer += piece
        while (end := (_first_cut(buffer) if first else _cut(buffer))) > 0:
            first = False
            sentence, buffer = buffer[:end].strip(), buffer[end:].lstrip()
            if sentence:
                yield sentence
    if buffer.strip():
        yield buffer.strip()
