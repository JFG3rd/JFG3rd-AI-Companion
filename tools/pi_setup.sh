#!/usr/bin/env bash
# One-time setup on the Raspberry Pi (Raspberry Pi OS Bookworm or newer, Python >= 3.11).
# Creates pi-companion/.venv and installs the package with its dev tools.
set -euo pipefail

cd "$(dirname "$0")/../pi-companion"
python3 - <<'PY'
import sys
if sys.version_info < (3, 11):
    sys.exit(f"Python 3.11+ required, found {sys.version.split()[0]}")
PY
python3 -m venv .venv
.venv/bin/pip install --upgrade pip
.venv/bin/pip install -e '.[dev]'
echo
echo "Setup complete. Start the backend with:"
echo "  cd $(pwd) && .venv/bin/companion"
