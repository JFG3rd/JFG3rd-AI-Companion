"""Configuration loading: config/config.yaml plus environment overrides.

Environment overrides use ``COMPANION_<SECTION>__<KEY>`` (for example
``COMPANION_STACKCHAN__LISTEN_PORT=9000``). ``CLAUDE_MODEL`` sets ``llm.model``.
"""

from __future__ import annotations

import dataclasses
import os
from collections.abc import Mapping
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

import yaml

PACKAGE_ROOT = Path(__file__).resolve().parents[2]  # pi-companion/
DEFAULT_CONFIG_PATH = PACKAGE_ROOT / "config" / "config.yaml"
ENV_PREFIX = "COMPANION_"
AUDIO_ENDPOINTS = ("pi", "stackchan")


class ConfigError(ValueError):
    pass


@dataclass
class StackChanConfig:
    listen_host: str = "0.0.0.0"
    listen_port: int = 8765
    path: str = "/stackchan"
    ping_interval_s: float = 2.0
    request_timeout_s: float = 2.0
    presence_stale_s: float = 3.0
    hello_timeout_s: float = 5.0
    # M1.4: the TLS device port (client certificates from pairing); the plain port above is only for
    # the simulators on this Pi, and for devices with older firmware while allow_plain is on.
    tls_port: int = 8766
    allow_plain: bool = False


@dataclass
class LoggingConfig:
    level: str = "INFO"
    dir: str = "logs"


@dataclass
class LatencyConfig:
    enabled: bool = True
    file: str = "logs/latency.jsonl"
    max_mb: float = 5.0  # rotate past this size (0: never)
    backups: int = 6  # rotated files kept (latency.jsonl.1 ..)


@dataclass
class LLMConfig:
    provider: str = "anthropic"
    model: str | None = None


@dataclass
class AudioConfig:
    input: str = "pi"
    output: str = "pi"


@dataclass
class WebConfig:
    enabled: bool = True
    listen_host: str = "0.0.0.0"
    listen_port: int = 8080
    # Required to open the page. None: a random one is generated at start and
    # logged (set COMPANION_WEB__PASSWORD or web.password to keep it stable).
    password: str | None = None
    # M1.4: HTTPS with the robot's own CA on tls_port; listen_port then only redirects and offers the CA.
    tls: bool = True
    tls_port: int = 8443
    state_interval_s: float = 0.5  # live state pushed to open pages


@dataclass
class VisionConfig:
    """Eye contact (M9 slice 2): faces found on the Pi in the head camera's live view."""

    backend: str = "cpu"  # cpu (OpenCV YuNet) | hailo (the Hailo-8L, after the Pi swap)
    model: str = "models/face_detection_yunet_2023mar.onnx"  # tools/get_vision.sh fetches it
    score: float = 0.7  # the detector's own threshold


@dataclass
class AppConfig:
    stackchan: StackChanConfig = field(default_factory=StackChanConfig)
    logging: LoggingConfig = field(default_factory=LoggingConfig)
    latency: LatencyConfig = field(default_factory=LatencyConfig)
    llm: LLMConfig = field(default_factory=LLMConfig)
    audio: AudioConfig = field(default_factory=AudioConfig)
    web: WebConfig = field(default_factory=WebConfig)
    vision: VisionConfig = field(default_factory=VisionConfig)
    personality_file: str = "config/personality.yaml"
    base_dir: Path = PACKAGE_ROOT

    def resolve(self, relative: str) -> Path:
        """Resolve a config path relative to the pi-companion directory."""
        p = Path(relative)
        return p if p.is_absolute() else self.base_dir / p


_SECTIONS = {f.name: f for f in dataclasses.fields(AppConfig) if dataclasses.is_dataclass(f.default_factory)}


def _coerce(value: Any, default: Any, where: str) -> Any:
    """Convert YAML/env values to the type of the dataclass default."""
    if value is None:
        return None
    if isinstance(default, bool):
        if isinstance(value, bool):
            return value
        text = str(value).strip().lower()
        if text in ("1", "true", "yes", "on"):
            return True
        if text in ("0", "false", "no", "off"):
            return False
        raise ConfigError(f"{where}: expected a boolean, got {value!r}")
    try:
        if isinstance(default, int):
            return int(value)
        if isinstance(default, float):
            return float(value)
    except (TypeError, ValueError) as exc:
        raise ConfigError(f"{where}: expected {type(default).__name__}, got {value!r}") from exc
    return str(value) if isinstance(default, str) else value


def _apply(section_obj: Any, values: Mapping[str, Any], section: str) -> None:
    known = {f.name: f for f in dataclasses.fields(section_obj)}
    for key, value in values.items():
        if key not in known:
            raise ConfigError(f"unknown config key {section}.{key}")
        default = getattr(type(section_obj)(), key)
        setattr(section_obj, key, _coerce(value, default, f"{section}.{key}"))


def load_config(path: Path | None = None, env: Mapping[str, str] | None = None) -> AppConfig:
    env = os.environ if env is None else env
    path = Path(path) if path else DEFAULT_CONFIG_PATH
    raw: dict[str, Any] = {}
    if path.exists():
        raw = yaml.safe_load(path.read_text()) or {}
    elif path != DEFAULT_CONFIG_PATH:
        raise ConfigError(f"config file not found: {path}")

    cfg = AppConfig(base_dir=path.resolve().parent.parent if path.exists() else PACKAGE_ROOT)
    for key, value in raw.items():
        if key in _SECTIONS:
            _apply(getattr(cfg, key), value or {}, key)
        elif key == "personality_file":
            cfg.personality_file = str(value)
        else:
            raise ConfigError(f"unknown config section {key!r}")

    for name, value in env.items():
        if not name.startswith(ENV_PREFIX) or "__" not in name:
            continue
        section, _, key = name[len(ENV_PREFIX) :].lower().partition("__")
        if section not in _SECTIONS:
            raise ConfigError(f"{name}: unknown config section {section!r}")
        _apply(getattr(cfg, section), {key: value}, section)

    if env.get("CLAUDE_MODEL"):
        cfg.llm.model = env["CLAUDE_MODEL"]

    for endpoint in ("input", "output"):
        if getattr(cfg.audio, endpoint) not in AUDIO_ENDPOINTS:
            raise ConfigError(f"audio.{endpoint} must be one of {AUDIO_ENDPOINTS}")
    return cfg
