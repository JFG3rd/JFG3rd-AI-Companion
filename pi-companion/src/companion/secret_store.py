"""Secrets entered on the control panel (the Anthropic API key), kept on the Pi only.

The file (``state/secrets.json``) is readable by the companion's user only (mode 600), lives
in the git-ignored ``state/`` folder and is never logged. The panel never gets a secret back:
it sees only whether one is set and its last four characters.
"""

from __future__ import annotations

import contextlib
import json
import os
from pathlib import Path


class SecretStore:
    def __init__(self, path: Path | None) -> None:
        self._path = path  # None: kept in memory only (tests)
        self._values: dict[str, str] = {}
        with contextlib.suppress(OSError, ValueError, TypeError, AttributeError):
            data = json.loads(path.read_text())  # type: ignore[union-attr]
            self._values = {k: v for k, v in data.items() if isinstance(k, str) and isinstance(v, str)}

    def get(self, name: str) -> str | None:
        return self._values.get(name) or None

    def set(self, name: str, value: str) -> None:
        self._values[name] = value
        self._write()

    def remove(self, name: str) -> bool:
        if self._values.pop(name, None) is None:
            return False
        self._write()
        return True

    def _write(self) -> None:
        if self._path is None:
            return
        self._path.parent.mkdir(parents=True, exist_ok=True)
        tmp = self._path.with_suffix(".tmp")
        with contextlib.suppress(FileNotFoundError):
            tmp.unlink()
        fd = os.open(tmp, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
        with os.fdopen(fd, "w") as f:
            json.dump(self._values, f)
        os.replace(tmp, self._path)
        os.chmod(self._path, 0o600)


def hint(secret: str | None) -> str | None:
    """What the panel may show of a secret: its last four characters."""
    return f"…{secret[-4:]}" if secret and len(secret) >= 12 else ("set" if secret else None)
