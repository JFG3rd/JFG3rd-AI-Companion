#!/usr/bin/env bash
# Download the Piper voices the companion speaks with (English, German) into
# pi-companion/state/voices/ (kept across deploys). Run on the Pi once.
set -euo pipefail
DIR="$(cd "$(dirname "$0")/../pi-companion" && pwd)/state/voices"
BASE="https://huggingface.co/rhasspy/piper-voices/resolve/v1.0.0"
mkdir -p "$DIR"
for v in en/en_US/lessac/medium/en_US-lessac-medium de/de_DE/thorsten/medium/de_DE-thorsten-medium; do
  name="$(basename "$v")"
  for ext in onnx onnx.json; do
    [[ -s "$DIR/$name.$ext" ]] || curl -fL --retry 3 -o "$DIR/$name.$ext" "$BASE/$v.$ext"
  done
  echo "voice $name ready"
done
