"""The voices the robot can speak with, and which one each language uses.

A choice of Piper voices (rhasspy/piper-voices v1.0.0) in English and German:
women's and men's voices, several accents, and voices with many speakers
(pick one by number). `kind` is what the voice's author or name says
("female", "male"), "many" for multi-speaker sets, "" where nobody says; the
panel's Preview is the way to judge a voice. Pitch and speed shape any of them
further. The choice per language lives in state/voice.json.

Download: `python -m companion.audio.voices download [all | ID ...]`
(tools/get_voices.sh), into state/voices/.
"""

from __future__ import annotations

import json
import logging
import sys
import urllib.request
from dataclasses import dataclass
from pathlib import Path

log = logging.getLogger(__name__)

BASE_URL = "https://huggingface.co/rhasspy/piper-voices/resolve/v1.0.0"
LANGS = ("en", "de")
PITCH_RANGE = (-25, 25)  # percent
SPEED_RANGE = (70, 140)  # percent


@dataclass(frozen=True)
class Voice:
    id: str  # e.g. en_US-ryan-medium
    kind: str  # female | male | many | ""
    accent: str
    speakers: int = 1
    note: str = ""

    @property
    def lang(self) -> str:
        return self.id[:2]

    @property
    def name(self) -> str:
        """The short name: ryan, thorsten_emotional, ..."""
        return self.id.split("-")[1]

    @property
    def label(self) -> str:
        bits = [self.name.replace("_", " ").title()]
        bits.append(", ".join(b for b in (self.kind if self.kind != "many" else "", self.accent) if b))
        if self.speakers > 1:
            bits.append(f"{self.speakers} speakers")
        if self.note:
            bits.append(self.note)
        return " · ".join(b for b in bits if b)

    @property
    def url_path(self) -> str:
        lang_region, name, quality = self.id.split("-")
        return f"{lang_region[:2]}/{lang_region}/{name}/{quality}/{self.id}"


CATALOGUE: tuple[Voice, ...] = (
    # English, women
    Voice("en_US-lessac-medium", "female", "US"),
    Voice("en_US-amy-medium", "female", "US"),
    Voice("en_US-kristin-medium", "female", "US"),
    Voice("en_US-ljspeech-medium", "female", "US"),
    Voice("en_GB-alba-medium", "female", "Scottish"),
    Voice("en_GB-cori-medium", "female", "UK"),
    Voice("en_GB-southern_english_female-low", "female", "Southern English", note="lower quality"),
    # English, men
    Voice("en_US-ryan-medium", "male", "US"),
    Voice("en_US-joe-medium", "male", "US"),
    Voice("en_US-john-medium", "male", "US"),
    Voice("en_US-norman-medium", "male", "US"),
    Voice("en_GB-alan-medium", "male", "UK"),
    Voice("en_GB-northern_english_male-medium", "male", "Northern English"),
    # English, others and many speakers
    Voice("en_US-sam-medium", "", "US"),
    Voice("en_GB-vctk-medium", "many", "UK, many accents", speakers=109),
    Voice("en_US-libritts_r-medium", "many", "US", speakers=904),
    # German, men
    Voice("de_DE-thorsten-medium", "male", "German"),
    Voice("de_DE-thorsten_emotional-medium", "male", "German", speakers=8, note="moods by speaker number"),
    Voice("de_DE-karlsson-low", "male", "German", note="lower quality"),
    Voice("de_DE-pavoque-low", "male", "German", note="lower quality"),
    # German, women
    Voice("de_DE-kerstin-low", "female", "German", note="lower quality"),
    Voice("de_DE-ramona-low", "female", "German", note="lower quality"),
    Voice("de_DE-eva_k-x_low", "female", "German", note="lowest quality"),
    # German, many speakers
    Voice("de_DE-mls-medium", "many", "German", speakers=236),
)
BY_ID = {v.id: v for v in CATALOGUE}
DEFAULTS = {"en": "en_US-lessac-medium", "de": "de_DE-thorsten-medium"}


def find(lang: str, name: str) -> Voice | None:
    """A voice by full id or short name (ryan, thorsten_emotional) in that language."""
    name = name.lower()
    for v in CATALOGUE:
        if v.lang == lang and name in (v.id.lower(), v.name.lower()):
            return v
    return None


@dataclass
class VoiceChoice:
    voice: str
    speaker: int = 0
    pitch: int = 0  # percent: + higher, - deeper
    speed: int = 100  # percent

    def as_dict(self) -> dict[str, int | str]:
        return {"voice": self.voice, "speaker": self.speaker, "pitch": self.pitch, "speed": self.speed}


class VoiceSettings:
    """Which voice each language speaks with; kept in a small JSON file."""

    def __init__(self, path: Path | None = None) -> None:
        self._path = path
        self.choice = {lang: VoiceChoice(DEFAULTS[lang]) for lang in LANGS}
        if path is not None and path.exists():
            try:
                for lang, c in json.loads(path.read_text()).items():
                    if lang in LANGS and isinstance(c, dict) and c.get("voice") in BY_ID:
                        if BY_ID[c["voice"]].lang != lang:
                            continue
                        self.choice[lang] = self._valid(
                            VoiceChoice(
                                str(c["voice"]),
                                int(c.get("speaker", 0)),
                                int(c.get("pitch", 0)),
                                int(c.get("speed", 100)),
                            )
                        )
            except (OSError, ValueError, TypeError) as exc:
                log.warning("ignoring unreadable %s: %s", path, exc)

    @staticmethod
    def _valid(c: VoiceChoice) -> VoiceChoice:
        c.speaker = min(max(c.speaker, 0), BY_ID[c.voice].speakers - 1)
        c.pitch = min(max(c.pitch, PITCH_RANGE[0]), PITCH_RANGE[1])
        c.speed = min(max(c.speed, SPEED_RANGE[0]), SPEED_RANGE[1])
        return c

    def update(self, lang: str, **changes: int | str) -> VoiceChoice:
        c = self.choice[lang]
        if "voice" in changes and changes["voice"] != c.voice:
            c.voice, c.speaker = str(changes["voice"]), 0  # another voice: its first speaker
        for key in ("speaker", "pitch", "speed"):
            if key in changes:
                setattr(c, key, int(changes[key]))
        self._valid(c)
        self._save()
        return c

    def reset(self, lang: str) -> VoiceChoice:
        self.choice[lang] = VoiceChoice(DEFAULTS[lang])
        self._save()
        return self.choice[lang]

    def as_dict(self) -> dict[str, dict[str, int | str]]:
        return {lang: c.as_dict() for lang, c in self.choice.items()}

    def _save(self) -> None:
        if self._path is None:
            return
        try:
            self._path.parent.mkdir(parents=True, exist_ok=True)
            tmp = self._path.with_suffix(".tmp")
            tmp.write_text(json.dumps(self.as_dict(), indent=1))
            tmp.replace(self._path)
        except OSError as exc:
            log.warning("could not save %s: %s", self._path, exc)


def download(voices_dir: Path, ids: list[str]) -> int:
    """Fetch the voices that are not there yet; returns how many failed."""
    voices_dir.mkdir(parents=True, exist_ok=True)
    failed = 0
    for vid in ids:
        v = BY_ID.get(vid)
        if v is None:
            print(f"unknown voice {vid}", file=sys.stderr)
            failed += 1
            continue
        for ext in ("onnx.json", "onnx"):  # the model last: its presence means complete
            dest = voices_dir / f"{v.id}.{ext}"
            if dest.exists() and dest.stat().st_size > 0:
                continue
            tmp = dest.with_suffix(dest.suffix + ".part")
            try:
                urllib.request.urlretrieve(f"{BASE_URL}/{v.url_path}.{ext}", tmp)
                tmp.replace(dest)
            except OSError as exc:
                print(f"{v.id}.{ext}: {exc}", file=sys.stderr)
                tmp.unlink(missing_ok=True)
                failed += 1
                break
        else:
            print(f"voice {v.id} ready")
    return failed


def main(argv: list[str]) -> int:
    if len(argv) < 2 or argv[0] != "download":
        print("usage: python -m companion.audio.voices download all | ID ...", file=sys.stderr)
        return 2
    ids = [v.id for v in CATALOGUE] if argv[1:] == ["all"] else argv[1:]
    voices_dir = Path(__file__).resolve().parents[3] / "state" / "voices"
    return 1 if download(voices_dir, ids) else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
