#!/usr/bin/env bash
# Copy the Pi-side code (pi-companion/, shared/, tools/) to the Raspberry Pi over SSH.
# For day-to-day iteration; a `git clone` on the Pi works just as well.
#
#   tools/deploy_pi.sh pi@raspberrypi.local [remote_dir]
#   PI_HOST=pi@raspberrypi.local tools/deploy_pi.sh
#
# The remote .venv and logs/ are never touched.
set -euo pipefail

PI="${1:-${PI_HOST:-}}"
DIR="${2:-${PI_DIR:-JFG3rd-AI-Companion}}"
if [[ -z "$PI" ]]; then
  echo "usage: $0 user@host [remote_dir]   (or set PI_HOST)" >&2
  exit 2
fi
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
# state/ holds what the companion remembers (e.g. sizes per body figure): never overwrite it.
EXCLUDES=(--exclude .venv --exclude logs --exclude state --exclude __pycache__ --exclude '*.egg-info'
          --exclude .pytest_cache --exclude .ruff_cache)

ssh "$PI" "mkdir -p '$DIR'"
rsync -az --delete "${EXCLUDES[@]}" "$ROOT/pi-companion/" "$PI:$DIR/pi-companion/"
rsync -az --delete "$ROOT/shared/" "$PI:$DIR/shared/"
rsync -az --delete "${EXCLUDES[@]}" "$ROOT/tools/" "$PI:$DIR/tools/"

echo "Deployed to $PI:$DIR"
echo "First time on this Pi:   ssh $PI 'cd $DIR && tools/pi_setup.sh'"
echo "Run:                     ssh -t $PI 'cd $DIR/pi-companion && .venv/bin/companion'"
