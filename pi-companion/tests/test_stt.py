"""Speech-to-text engines (2026-12-07): whisper.cpp's short window, the English/German choice, and
which engine the companion uses."""

from __future__ import annotations

import pytest

from companion.audio import stt as stt_mod
from companion.audio.stt import (
    WhisperCpp,
    WhisperStt,
    audio_ctx,
    pick_language,
    without_repeats,
    without_sound_labels,
)
from companion.cli import CommandError, parse_command


def test_the_window_is_the_audio_plus_two_seconds_in_steps() -> None:
    assert audio_ctx(0.0) == 128  # 2 s = 100 positions, rounded up to the step of 32
    assert audio_ctx(1.8) == 192  # 3.8 s = 190
    assert audio_ctx(7.0) == 480  # 9 s = 450
    assert audio_ctx(15.0) == 864
    assert audio_ctx(40.0) == 1500  # never past Whisper's 30 s


def test_only_english_or_german_wins() -> None:
    assert pick_language({"el": 0.5, "en": 0.3, "de": 0.1}) == ("en", pytest.approx(0.75))
    assert pick_language({"pl": 0.6, "de": 0.2, "en": 0.2})[0] in ("en", "de")
    assert pick_language({"de": 0.9, "en": 0.1}) == ("de", pytest.approx(0.9))
    assert pick_language({})[0] == "en"


def _install(tmp_path, cpp: list[str] = (), fw: list[str] = ()) -> None:
    (tmp_path / "cpp").mkdir(exist_ok=True)
    for size in cpp:
        (tmp_path / "cpp" / f"ggml-{size}-q8_0.bin").write_bytes(b"x")
    for size in fw:
        (tmp_path / size).mkdir()
        (tmp_path / size / "model.bin").write_bytes(b"x")


def test_auto_uses_whisper_cpp_where_installed(tmp_path, monkeypatch) -> None:
    monkeypatch.setattr(WhisperCpp, "available", staticmethod(lambda: True))
    _install(tmp_path, cpp=["base"], fw=["base", "small"])
    s = WhisperStt(tmp_path)
    assert s.backend().name == "whisper.cpp"
    assert s.describe() == "base (whisper.cpp)"
    assert s.backend("small").name == "faster-whisper"  # no small whisper.cpp model: the old engine
    assert s.installed("small") and not s.installed("medium")


def test_without_whisper_cpp_it_is_faster_whisper(tmp_path, monkeypatch) -> None:
    monkeypatch.setattr(WhisperCpp, "available", staticmethod(lambda: False))
    _install(tmp_path, cpp=["base"], fw=["base"])
    s = WhisperStt(tmp_path)
    assert s.backend().name == "faster-whisper"
    assert s.installed("base")


def test_the_choice_is_kept(tmp_path, monkeypatch) -> None:
    monkeypatch.setattr(WhisperCpp, "available", staticmethod(lambda: True))
    _install(tmp_path, cpp=["base", "small"], fw=["base"])
    s = WhisperStt(tmp_path)
    s.choose(size="small")
    s.choose(engine="faster-whisper")
    again = WhisperStt(tmp_path)
    assert (again.size, again.engine) == ("small", "faster-whisper")
    assert not again.installed("small")  # faster-whisper has no small model here
    with pytest.raises(ValueError):
        again.choose(engine="whisper")


class FakeModel:
    """pywhispercpp's Model: language probabilities and one segment; records the settings."""

    def __init__(self, probs: dict[str, float]) -> None:
        self.probs = probs
        self.calls: list[dict] = []

    def auto_detect_language(self, audio):
        best = max(self.probs, key=self.probs.get)
        return (best, self.probs[best]), self.probs

    def transcribe(self, audio, **params):
        self.calls.append({"samples": len(audio), **params})
        return [type("Seg", (), {"text": " hello there "})()]


def test_whisper_cpp_decides_the_language_then_transcribes_in_a_short_window(tmp_path) -> None:
    cpp = WhisperCpp(tmp_path)
    fake = FakeModel({"el": 0.6, "en": 0.3, "de": 0.1})
    cpp._models["base"], cpp._locks["base"] = fake, stt_mod.threading.Lock()
    pcm = b"\0\0" * 16000 * 3  # 3 s
    t = cpp.transcribe(pcm, "base", hint="thanks")
    assert (t.text, t.language, t.model) == ("hello there", "en", "base (whisper.cpp)")
    assert t.language_prob == pytest.approx(0.75)
    call = fake.calls[-1]
    assert call["language"] == "en" and call["audio_ctx"] == audio_ctx(3.0)
    assert call["initial_prompt"] == "" and call["max_tokens"] == 16 + 24  # no hint: it made loops
    cpp.transcribe(b"\0\0" * 8000, "base", language="de")  # 0.5 s: padded by 0.4 s each side
    call = fake.calls[-1]
    assert call["language"] == "de" and call["samples"] == 8000 + 2 * 6400


def test_missing_whisper_cpp_model_says_how_to_get_it(tmp_path) -> None:
    with pytest.raises(stt_mod.SttUnavailable, match="get_whisper_cpp"):
        WhisperCpp(tmp_path).transcribe(b"\0\0" * 1600, "base")


def test_listen_engine_parsing() -> None:
    assert parse_command("listen engine whisper.cpp").args == ("engine", "whisper.cpp")
    assert parse_command("listen engine auto").args == ("engine", "auto")
    with pytest.raises(CommandError):
        parse_command("listen engine fast")


def test_sound_labels_are_not_speech() -> None:
    assert without_sound_labels("[BLANK_AUDIO]") == ""
    assert without_sound_labels(" (upbeat music) ") == ""
    assert without_sound_labels("[POPPING] Stop following me.") == "Stop following me."
    assert without_sound_labels("*hustet* Danke.") == "Danke."
    assert without_sound_labels("Call me (if you can) later.") == "Call me (if you can) later."


def test_a_loop_is_kept_once() -> None:
    assert without_repeats("tense. tense. tense.") == "tense"
    assert without_repeats("Stop it. Hold still. Hold still. Hold still.") == "Stop it. Hold still"
    assert without_repeats("no, no, no") == "no, no, no"
    assert without_repeats("Hold still. Hold still.") == "Hold still. Hold still."  # twice can be meant
