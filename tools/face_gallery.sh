#!/usr/bin/env bash
# Build the head's face for the Mac and draw every mood on a few looks:
# tools/face_gallery/out/index.html (needs SDL2: brew install sdl2).
set -euo pipefail
cd "$(dirname "$0")/face_gallery"
pio run -t exec
echo "open $(pwd)/out/index.html"
