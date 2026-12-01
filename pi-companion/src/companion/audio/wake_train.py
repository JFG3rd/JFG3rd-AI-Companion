"""Train a wake-phrase model for a typed phrase, on the Pi (M4 slice B, wake phrase stage 2).

    python -m companion.audio.wake_train "hey robot" [--state state] [--quick]

A lean version of openWakeWord's training: the phrase is spoken by the Piper voices
already on the Pi (multi-speaker English and German sets, varied speed and
expression), mixed with noise and room echo, and turned into openWakeWord's own
features (its melspectrogram and embedding models, as when listening). A small
network learns to tell those from:

* openWakeWord's precomputed features of ~460 hours of everyday audio (the first
  4 GB of its ACAV100M set, downloaded once into state/wake_train/data/),
* similar-sounding phrases and parts of the phrase, spoken by the same voices,
* the room recordings in state/recordings/.

It then measures how often it would wake in 10.7 hours of other audio (openWakeWord's
validation set) and how many held-out voices it hears, and writes
state/wake/<phrase>_v1.onnx (+ .json with those numbers). Progress goes to
state/wake_train/<phrase>/progress.json for the control panel. It runs at low
priority with 2 threads so the companion keeps going; finished steps are kept,
so a stopped run continues where it was.
"""

from __future__ import annotations

import argparse
import json
import os
import random
import re
import sys
import time
import zlib
from difflib import SequenceMatcher
from pathlib import Path
from typing import Any

THREADS = 2
os.environ.setdefault("OMP_NUM_THREADS", str(THREADS))  # before numpy/onnxruntime/torch load

import numpy as np  # noqa: E402

SR = 16000
CLIP = 32000  # 2 s windows: 16 embedding frames, like openWakeWord's own models
FRAMES = 16
DATA_URL = "https://huggingface.co/datasets/davidscripka/openwakeword_features/resolve/main/"
NEG_FILE = "openwakeword_features_ACAV100M_2000_hrs_16bit.npy"  # (5625000, 16, 96) float16, 17.3 GB
NEG_BYTES = 4_000_000_000  # only the first ~4 GB: ~1.3 M windows, ~460 hours
VAL_FILE = "validation_set_features.npy"  # (481345, 96) float32: 10.7 h of frames, 80 ms each
FRAME_S = 0.08
WAKE_THRESHOLD = 0.7  # as in listening.py
WAKE_HITS = 2

# Everyday words (English and German) for phrases that sound alike but are not the phrase.
COMMON = """hey hay hi high hello hallo okay ok yes no now know robot rabbit robert rob bob road row
boat bot about abbot ribbon rocket robin ruby rowboat the a and to of in it is that you he she we they
what where when why how who here there this that one two three time today tomorrow please thanks thank
good morning night evening weather music play stop start go come look turn light lights phone call
mother father daughter son friend doctor nurse coffee tea water bread table window door kitchen
ja nein bitte danke guten morgen tag abend nacht heute morgen jetzt hier dort was wo wann warum wie
wer roboter robert rotor ruder rudi hey hallo eins zwei drei kaffee wasser fenster tür licht musik
mutter vater tochter sohn freund arzt schwester essen trinken schlafen gehen kommen schauen machen""".split()

SENTENCES = [
    "What time is it?",
    "Turn on the lights, please.",
    "I would like a cup of tea.",
    "The weather is nice today.",
    "Can you hear me?",
    "Let's watch the news.",
    "My daughter is calling later.",
    "Where are my glasses?",
    "Good morning, how are you?",
    "That was a lovely dinner.",
    "Wie spät ist es?",
    "Mach bitte das Licht an.",
    "Das Wetter ist heute schön.",
    "Hörst du mich?",
    "Meine Tochter ruft später an.",
    "Wo ist meine Brille?",
    "Guten Morgen, wie geht es dir?",
    "Das Essen war sehr lecker.",
]


# ---------------------------------------------------------------------- progress
class Progress:
    def __init__(self, path: Path, phrase: str) -> None:
        self.path = path
        self.data: dict[str, Any] = {"phrase": phrase, "started": time.strftime("%Y-%m-%d %H:%M:%S")}
        with_old = self._read()
        if with_old.get("started"):
            self.data["started"] = with_old["started"]

    def _read(self) -> dict[str, Any]:
        try:
            return json.loads(self.path.read_text())
        except (OSError, ValueError):
            return {}

    def __call__(self, stage: str, pct: float, message: str, **extra: Any) -> None:
        self.data.update(stage=stage, pct=round(pct, 1), message=message, updated=time.time(), **extra)
        self.path.parent.mkdir(parents=True, exist_ok=True)
        tmp = self.path.with_suffix(".tmp")
        tmp.write_text(json.dumps(self.data))
        tmp.replace(self.path)
        print(f"[{stage} {pct:5.1f} %] {message}", flush=True)


def slug(phrase: str) -> str:
    return re.sub(r"[^a-z0-9äöüß]+", "_", phrase.lower()).strip("_")[:40] or "phrase"


# ---------------------------------------------------------------------- data
def download(url: str, dest: Path, max_bytes: int | None, progress: Progress, label: str) -> None:
    """Fetch url into dest (at most max_bytes), resuming a partial file."""
    import requests

    have = dest.stat().st_size if dest.exists() else 0
    total = max_bytes
    if total is None:
        head = requests.head(url, allow_redirects=True, timeout=30)
        total = int(head.headers.get("content-length", 0)) or None
    if total is not None and have >= total:
        return
    headers = {"Range": f"bytes={have}-{total - 1 if total else ''}"}
    with requests.get(url, headers=headers, stream=True, allow_redirects=True, timeout=60) as r:
        r.raise_for_status()
        if have and r.status_code != 206:  # the server ignored the range: start over
            have = 0
        dest.parent.mkdir(parents=True, exist_ok=True)
        last = 0.0
        with dest.open("ab" if have else "wb") as f:
            for chunk in r.iter_content(1 << 20):
                if total is not None and have + len(chunk) > total:
                    chunk = chunk[: total - have]
                f.write(chunk)
                have += len(chunk)
                if time.monotonic() - last > 5:
                    last = time.monotonic()
                    pct = 100 * have / total if total else 0
                    progress("download", pct, f"{label}: {have / 1e9:.2f} of {(total or 0) / 1e9:.2f} GB")
                if total is not None and have >= total:
                    break


def open_npy(path: Path) -> np.ndarray:
    """A (possibly cut-off) .npy file as a memory map: as many whole rows as were downloaded."""
    with path.open("rb") as f:
        version = np.lib.format.read_magic(f)
        fmt = np.lib.format
        read = fmt.read_array_header_1_0 if version == (1, 0) else fmt.read_array_header_2_0
        shape, fortran, dtype = read(f)
        offset = f.tell()
    assert not fortran
    row = int(np.prod(shape[1:])) * dtype.itemsize
    rows = min(shape[0], (path.stat().st_size - offset) // row)
    return np.memmap(path, dtype=dtype, mode="r", offset=offset, shape=(rows, *shape[1:]))


# ---------------------------------------------------------------------- speech
def voice_list(voices_dir: Path) -> list[tuple[str, int]]:
    """(voice id, speakers) of every installed Piper voice."""
    out = []
    for cfg in sorted(voices_dir.glob("*.onnx.json")):
        try:
            n = int(json.loads(cfg.read_text()).get("num_speakers", 1) or 1)
        except (OSError, ValueError):
            continue
        out.append((cfg.name[: -len(".onnx.json")], n))
    return out


def synthesize(
    voices_dir: Path,
    jobs: list[tuple[str, int, str, float, float]],
    out: Path,
    progress: Progress,
    stage: str,
    label: str,
) -> None:
    """jobs: (voice, speaker, text, length_scale, noise_scale) -> 16 kHz int16 clips, saved as out (.npz)."""
    if out.exists():
        return
    from piper import PiperVoice, SynthesisConfig

    from companion.audio.tts import resample

    clips: list[np.ndarray] = []
    by_voice: dict[str, list[tuple[int, str, float, float]]] = {}
    for v, spk, text, length, noise in jobs:
        by_voice.setdefault(v, []).append((spk, text, length, noise))
    done = 0
    for v, items in by_voice.items():
        voice = PiperVoice.load(str(voices_dir / f"{v}.onnx"))
        multi = (getattr(voice.config, "num_speakers", 1) or 1) > 1
        for spk, text, length, noise in items:
            cfg = SynthesisConfig(
                speaker_id=spk if multi else None,
                length_scale=length * (getattr(voice.config, "length_scale", None) or 1.0),
                noise_scale=noise,
                noise_w_scale=0.8,
            )
            pcm = b"".join(c.audio_int16_bytes for c in voice.synthesize(text, syn_config=cfg))
            clips.append(np.frombuffer(resample(pcm, voice.config.sample_rate), dtype=np.int16))
            done += 1
            if done % 25 == 0:
                progress(stage, 100 * done / len(jobs), f"{label}: {done} of {len(jobs)} spoken")
        del voice
    tmp = out.with_suffix(".tmp.npz")
    np.savez(tmp, *clips)
    tmp.replace(out)


def load_clips(path: Path) -> list[np.ndarray]:
    with np.load(path) as z:
        return [z[k] for k in z.files]


def trim(clip: np.ndarray) -> np.ndarray:
    """Cut the silence Piper leaves around the words."""
    x = np.abs(clip.astype(np.float32))
    loud = np.flatnonzero(x > 0.02 * (x.max() or 1))
    if loud.size == 0:
        return clip
    return clip[max(0, loud[0] - 800) : loud[-1] + 1600]


def similar_texts(phrase: str, n: int, rng: random.Random) -> list[str]:
    """Phrases that sound like the wake phrase but are not it: parts of it, words swapped for
    similar ones, and everyday sentences."""
    words = phrase.split()
    alike = {
        w: [c for c in COMMON if c != w and SequenceMatcher(None, w, c).ratio() >= 0.5] or COMMON
        for w in words
    }
    out: list[str] = []
    out += words if len(words) > 1 else []
    while len(out) < n:
        r = rng.random()
        if r < 0.55:  # one word swapped
            i = rng.randrange(len(words))
            out.append(" ".join(rng.choice(alike[words[i]]) if j == i else w for j, w in enumerate(words)))
        elif r < 0.7 and len(words) > 1:  # a part with another word
            keep = rng.randrange(len(words))
            other = rng.choice(COMMON)
            out.append(f"{words[keep]} {other}" if rng.random() < 0.5 else f"{other} {words[keep]}")
        elif r < 0.85:
            out.append(" ".join(rng.choice(COMMON) for _ in range(rng.randint(1, 3))))
        else:
            out.append(rng.choice(SENTENCES))
    return [t for t in out if t.lower() != phrase.lower()][:n]


# ---------------------------------------------------------------------- augmentation
def room_noise(recordings: Path) -> np.ndarray:
    parts = []
    for wav in sorted(recordings.glob("*.wav")):
        import wave

        with wave.open(str(wav)) as w:
            if w.getframerate() == SR and w.getsampwidth() == 2 and w.getnchannels() == 1:
                parts.append(np.frombuffer(w.readframes(w.getnframes()), dtype=np.int16))
    return np.concatenate(parts).astype(np.float32) if parts else np.zeros(0, np.float32)


def augment(clip: np.ndarray, rng: np.random.Generator, noise_bank: np.ndarray, at_end: bool) -> np.ndarray:
    """One 2 s window: the clip (ending near the window's end if at_end, else anywhere), echo,
    noise at 5-30 dB below the speech, a random level, sometimes a cheap microphone's sound."""
    x = trim(clip).astype(np.float32)[-CLIP + 1600 :]
    out = np.zeros(CLIP, np.float32)
    if at_end:
        end = CLIP - int(rng.uniform(0.0, 0.25) * SR)
    else:
        end = int(rng.uniform(x.size, CLIP)) if x.size < CLIP else CLIP
    start = max(0, end - x.size)
    out[start:end] = x[x.size - (end - start) :]
    if rng.random() < 0.6:  # a room: exponentially decaying noise as the impulse response
        rt60 = rng.uniform(0.15, 0.7)
        n = int(rt60 * SR)
        ir = rng.standard_normal(n) * np.exp(-6.9 * np.arange(n) / n)
        ir[0] = 1.0 / rng.uniform(0.3, 1.0)
        wet = np.fft.irfft(np.fft.rfft(out, 2 * CLIP) * np.fft.rfft(ir, 2 * CLIP))[:CLIP]
        out = wet * (np.abs(out).max() / (np.abs(wet).max() or 1))
    speech_rms = np.sqrt(np.mean(out[start:end] ** 2)) or 1.0
    if rng.random() < 0.5 and noise_bank.size > CLIP:
        s = rng.integers(0, noise_bank.size - CLIP)
        noise = noise_bank[s : s + CLIP].copy()
    else:  # white to pink-ish noise
        noise = rng.standard_normal(CLIP).astype(np.float32)
        if rng.random() < 0.5:
            noise = np.cumsum(noise) * 0.02
            noise -= np.convolve(noise, np.ones(400) / 400, mode="same")
    noise_rms = np.sqrt(np.mean(noise**2)) or 1.0
    out += noise * (speech_rms / noise_rms) * 10 ** (-rng.uniform(5, 30) / 20)
    if rng.random() < 0.3:  # a cheap microphone: less bass and treble
        out = np.convolve(out, np.array([-0.25, 0.5, 0.75, 0.5, -0.25]) / 1.25, mode="same")
    peak = np.abs(out).max() or 1.0
    out *= 10 ** (rng.uniform(-30, -3) / 20) * 32767 / peak
    return np.clip(out, -32768, 32767).astype(np.int16)


def features(wake_dir: Path, windows: np.ndarray, progress: Progress, label: str) -> np.ndarray:
    """openWakeWord's (N, 16, 96) features of (N, 32000) int16 windows."""
    from openwakeword.utils import AudioFeatures

    af = AudioFeatures(
        melspec_model_path=str(wake_dir / "melspectrogram.onnx"),
        embedding_model_path=str(wake_dir / "embedding_model.onnx"),
        inference_framework="onnx",
        ncpu=THREADS,
    )
    out = []
    step = 256
    for i in range(0, len(windows), step):
        emb = af.embed_clips(windows[i : i + step], batch_size=64, ncpu=THREADS)
        out.append(emb[:, -FRAMES:, :].astype(np.float16))
        progress(
            "features",
            100 * min(i + step, len(windows)) / len(windows),
            f"{label}: {min(i + step, len(windows))} of {len(windows)}",
        )
    return np.concatenate(out)


# ---------------------------------------------------------------------- model
def make_model(layer_dim: int = 32) -> Any:
    """openWakeWord's DNN (one block): Flatten, Linear+LayerNorm+ReLU, a block, Linear, Sigmoid."""
    import torch
    from torch import nn

    class Net(nn.Module):
        def __init__(self) -> None:
            super().__init__()
            self.flatten = nn.Flatten()
            self.layer1 = nn.Linear(FRAMES * 96, layer_dim)
            self.norm1 = nn.LayerNorm(layer_dim)
            self.layer2 = nn.Linear(layer_dim, layer_dim)
            self.norm2 = nn.LayerNorm(layer_dim)
            self.last = nn.Linear(layer_dim, 1)

        def forward(self, x: torch.Tensor) -> torch.Tensor:
            x = torch.relu(self.norm1(self.layer1(self.flatten(x))))
            x = torch.relu(self.norm2(self.layer2(x)))
            return torch.sigmoid(self.last(x))

    return Net()


def train(
    pos: np.ndarray,
    own_neg: np.ndarray,
    big_neg: np.ndarray,
    steps: int,
    progress: Progress,
    neg_weight: float = 1000.0,
) -> Any:
    import torch

    torch.set_num_threads(THREADS)
    torch.manual_seed(0)
    model = make_model()
    opt = torch.optim.Adam(model.parameters(), lr=1e-3)
    rng = np.random.default_rng(0)
    pos_t, own_t = torch.from_numpy(pos.astype(np.float32)), torch.from_numpy(own_neg.astype(np.float32))
    for step in range(steps):
        frac = step / steps
        lr = 1e-3 * min(1.0, (step + 1) / 500) * (0.5 * (1 + np.cos(np.pi * frac)))  # warm-up, cosine down
        for g in opt.param_groups:
            g["lr"] = lr
        xb = torch.cat(
            [
                pos_t[rng.integers(0, len(pos_t), 128)],
                own_t[rng.integers(0, len(own_t), 64)],
                torch.from_numpy(big_neg[rng.integers(0, len(big_neg), 256)].astype(np.float32)),
            ]
        )
        yb = torch.cat([torch.ones(128), torch.zeros(320)])[:, None]
        # Negatives count for more as training goes on: a false wake is worse than a missed one.
        w = torch.cat([torch.ones(128), torch.full((320,), 1.0 + (neg_weight - 1.0) * frac)])[:, None]
        loss = torch.nn.functional.binary_cross_entropy(model(xb).clamp(1e-6, 1 - 1e-6), yb, weight=w)
        opt.zero_grad()
        loss.backward()
        opt.step()
        if step % 250 == 0 or step == steps - 1:
            progress("train", 100 * (step + 1) / steps, f"step {step + 1} of {steps}, loss {loss.item():.4f}")
    model.eval()
    return model


def sample_rows(big: np.ndarray, n: int, rng: np.random.Generator, block: int = 64) -> np.ndarray:
    """n windows from all over the memory-mapped set, in small contiguous blocks: one contiguous slice
    covers only a few sources (that model woke 72 times an hour, 2026-12-01)."""
    n_blocks = max(1, n // block)
    starts = np.sort(rng.choice(max(1, len(big) - block), size=n_blocks, replace=False))
    return np.concatenate([np.asarray(big[s : s + block]) for s in starts])


def predict(model: Any, x: np.ndarray, batch: int = 4096) -> np.ndarray:
    import torch

    out = []
    with torch.no_grad():
        for i in range(0, len(x), batch):
            out.append(model(torch.from_numpy(np.asarray(x[i : i + batch], dtype=np.float32))).numpy()[:, 0])
    return np.concatenate(out) if out else np.zeros(0)


def false_wakes_per_hour(model: Any, val: np.ndarray) -> float:
    """Slide over the continuous validation frames as when listening: WAKE_HITS windows in a row
    at WAKE_THRESHOLD wake it; then 2 s of rest."""
    windows = np.lib.stride_tricks.sliding_window_view(val, (FRAMES, 96))[:, 0]
    scores = predict(model, windows)
    wakes, hits, rest = 0, 0, 0
    for s in scores:
        if rest:
            rest -= 1
            continue
        hits = hits + 1 if s >= WAKE_THRESHOLD else 0
        if hits >= WAKE_HITS:
            wakes, hits, rest = wakes + 1, 0, int(2 / FRAME_S)
    return wakes / (len(val) * FRAME_S / 3600)


def export(model: Any, path: Path) -> None:
    import torch

    tmp = path.with_suffix(".tmp.onnx")
    torch.onnx.export(
        model,
        torch.rand(1, FRAMES, 96),
        str(tmp),
        opset_version=13,
        dynamo=False,
        input_names=["input"],
        output_names=["output"],
    )
    tmp.replace(path)


# ---------------------------------------------------------------------- the run
def run(phrase: str, state: Path, quick: bool = False) -> dict[str, Any]:
    phrase = " ".join(phrase.lower().split())
    name = slug(phrase)
    work = state / "wake_train" / (name + ("_quick" if quick else ""))  # a quick run's data stays apart
    data = state / "wake_train" / "data"
    progress = Progress(work / "progress.json", phrase)
    rng = random.Random(name)
    nrng = np.random.default_rng(zlib.crc32(name.encode()))
    # 6000 steps with false wakes weighted up to 1000: measured 2026-12-01 on "hey robot", 69 % of
    # held-out voices, 1.8 false triggers per hour (longer training learnt the examples by heart:
    # 20000 steps woke 25-61 times an hour). Whisper then checks each trigger (listening.py).
    n_pos, n_test, n_adv, steps = (300, 60, 300, 2000) if quick else (3000, 300, 2000, 6000)
    try:
        os.nice(15)
    except OSError:
        pass

    progress("download", 0, "fetching everyday-audio features (once, ~4 GB)")
    download(DATA_URL + VAL_FILE, data / VAL_FILE, None, progress, "validation set")
    download(DATA_URL + NEG_FILE, data / NEG_FILE, NEG_BYTES, progress, "everyday audio")

    voices = voice_list(state / "voices")
    if not voices:
        raise RuntimeError("no Piper voices in state/voices (tools/get_voices.sh)")
    # Speakers: the multi-speaker sets give most of the variety; the last tenth of each set's
    # speakers (and one single voice) only speak in the test.
    train_pool, test_pool = [], []
    for v, n in voices:
        if n > 1:
            cut = max(1, int(n * 0.9))
            train_pool += [(v, s) for s in range(cut)]
            test_pool += [(v, s) for s in range(cut, n)]
        else:
            train_pool.append((v, 0))
    single = [(v, 0) for v, n in voices if n == 1]
    if single:
        held = rng.choice(single)
        train_pool.remove(held)
        test_pool.append(held)

    def jobs(
        pool: list[tuple[str, int]], texts: list[str], count: int
    ) -> list[tuple[str, int, str, float, float]]:
        return [
            (*rng.choice(pool), rng.choice(texts), rng.uniform(0.75, 1.35), rng.uniform(0.4, 0.9))
            for _ in range(count)
        ]

    variants = [
        phrase,
        phrase.capitalize() + "!",
        phrase.capitalize() + ".",
        phrase.replace(" ", ", ", 1) + "?",
    ]
    synthesize(
        state / "voices",
        jobs(train_pool, variants, n_pos),
        work / "pos_train.npz",
        progress,
        "speak",
        "the phrase",
    )
    synthesize(
        state / "voices",
        jobs(test_pool, variants, n_test),
        work / "pos_test.npz",
        progress,
        "speak",
        "the phrase (test voices)",
    )
    synthesize(
        state / "voices",
        jobs(train_pool, similar_texts(phrase, n_adv, rng), n_adv),
        work / "neg.npz",
        progress,
        "speak",
        "similar phrases",
    )

    feats = work / "features.npz"
    if not feats.exists():
        noise_bank = room_noise(state / "recordings")
        pos = [
            augment(c, nrng, noise_bank, True) for c in load_clips(work / "pos_train.npz") for _ in range(2)
        ]
        test = [augment(c, nrng, noise_bank, True) for c in load_clips(work / "pos_test.npz")]
        neg = [
            augment(c, nrng, noise_bank, rng.random() < 0.5)
            for c in load_clips(work / "neg.npz")
            for _ in range(2)
        ]
        if noise_bank.size > CLIP:  # the room itself, without the phrase
            for _ in range(min(500, n_adv)):
                s = nrng.integers(0, noise_bank.size - CLIP)
                neg.append(np.clip(noise_bank[s : s + CLIP], -32768, 32767).astype(np.int16))
        wake_dir = state / "wake"
        np.savez(
            feats.with_suffix(".tmp.npz"),
            pos=features(wake_dir, np.stack(pos), progress, "the phrase"),
            test=features(wake_dir, np.stack(test), progress, "test voices"),
            neg=features(wake_dir, np.stack(neg), progress, "similar phrases"),
        )
        feats.with_suffix(".tmp.npz").replace(feats)
    with np.load(feats) as f:
        pos, test, own_neg = f["pos"], f["test"], f["neg"]

    big = open_npy(data / NEG_FILE)
    progress("train", 0, f"loading {min(len(big), 400_000)} everyday-audio windows")
    big_neg = sample_rows(big, 400_000, nrng)  # ~1.2 GB in memory
    model = train(pos, own_neg, big_neg, steps, progress)
    del big_neg

    progress("check", 0, "measuring: held-out voices and 10.7 h of other audio")
    recall = float(np.mean(predict(model, test) >= WAKE_THRESHOLD))
    own_fp = float(np.mean(predict(model, own_neg) >= WAKE_THRESHOLD))
    fa = false_wakes_per_hour(model, open_npy(data / VAL_FILE))
    out = (work if quick else state / "wake") / f"{name}_v1.onnx"  # a quick run's model is not installed
    export(model, out)
    result = {
        "phrase": phrase,
        "model": out.stem,
        "recall": round(recall, 3),
        "similar_accepted": round(own_fp, 3),
        "false_wakes_per_hour": round(fa, 2),
        "trained": time.strftime("%Y-%m-%d %H:%M"),
        "verify": True,  # listening.py lets Whisper check each trigger
        "quick": quick,
    }
    out.with_suffix(".json").write_text(json.dumps(result, indent=1))
    progress(
        "done",
        100,
        f"done: hears {recall:.0%} of test voices; {fa:.2f} false wakes per hour of other audio",
        result=result,
    )
    return result


def main(argv: list[str] | None = None) -> int:
    p = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    p.add_argument("phrase")
    p.add_argument("--state", type=Path, default=Path("state"))
    p.add_argument("--quick", action="store_true", help="a small run to check the pipeline (minutes)")
    args = p.parse_args(argv)
    phrase = " ".join(args.phrase.lower().split())
    try:
        run(phrase, args.state, args.quick)
    except Exception as exc:  # the panel shows it
        Progress(args.state / "wake_train" / slug(phrase) / "progress.json", phrase)(
            "failed", 0, f"failed: {exc}", error=str(exc)
        )
        raise
    return 0


if __name__ == "__main__":
    sys.exit(main())
