#!/usr/bin/env bash
# Download the faster-whisper models the companion can listen with into
# pi-companion/state/stt/<size>/ (kept across deploys). Run on the Pi.
#
#   tools/get_stt_models.sh               base and small (~600 MB)
#   tools/get_stt_models.sh tiny medium   only these
#
# Needs: pip install -e '.[listen]' (faster-whisper).
set -euo pipefail
cd "$(dirname "$0")/../pi-companion"
# The downloader's own cache stays in the project (on the Pi ~/.cache belonged to root).
export HF_HOME="$PWD/state/stt/.hf"
for size in "${@:-base small}"; do
  for s in $size; do
    .venv/bin/python - "$s" <<'PY'
import sys
from pathlib import Path
from faster_whisper import download_model

size = sys.argv[1]
out = Path("state/stt") / size
if (out / "model.bin").exists():
    print(f"{size}: already there ({out})")
else:
    print(f"{size}: downloading...", flush=True)
    download_model(size, output_dir=str(out))
    print(f"{size}: ready ({out})")
PY
  done
done
sync  # a power cut right after a download once left empty files
