#!/usr/bin/env bash
# Faster speech-to-text (2026-12-07): whisper.cpp for the companion. Run on the Pi, after tools/pi_setup.sh.
#
#   tools/get_whisper_cpp.sh             build whisper.cpp; the tiny and base models (~125 MB)
#   tools/get_whisper_cpp.sh small       also (or only) these models
#
#  - builds pywhispercpp from source in pi-companion/.venv (~2 minutes): built for the Pi 5's own
#    processor it is 2.3x faster than the ready-made wheel (1.6 s against 0.7 s for 7 s of speech);
#  - repairs the build: its libraries look for each other in pip's deleted build folder, and the
#    libwhisper.so.1 link is missing; they are pointed at their own folder (patchelf, from PyPI);
#  - downloads the 8-bit models (ggml-<size>-q8_0.bin, from ggerganov/whisper.cpp on Hugging Face,
#    MIT) into pi-companion/state/stt/cpp/ and checks their SHA-256.
# Then restart the companion: systemctl --user restart companion
set -euo pipefail

TOOLS="$(cd "$(dirname "$0")" && pwd)"
cd "$TOOLS/../pi-companion"
[[ -x .venv/bin/pip ]] || { echo "no .venv: run tools/pi_setup.sh first"; exit 1; }

if ! .venv/bin/python -c "import pywhispercpp.model" 2>/dev/null; then
  echo "building whisper.cpp (pywhispercpp, ~2 minutes)..."
  .venv/bin/pip install -q --no-binary pywhispercpp 'pywhispercpp>=1.5.1' patchelf
  SP=$(.venv/bin/python -c "import sysconfig; print(sysconfig.get_paths()['purelib'])")
  lib=$(ls "$SP"/libwhisper.so.1.* | head -1)
  [[ -e "$SP/libwhisper.so.1" ]] || ln -s "$(basename "$lib")" "$SP/libwhisper.so.1"
  # Every copy: pip sometimes installs libwhisper.so.1 etc. as files of their own, not links.
  for f in "$SP"/_pywhispercpp*.so "$SP"/libwhisper.so* "$SP"/libggml*.so*; do
    [[ -L "$f" ]] || .venv/bin/patchelf --set-rpath '$ORIGIN' "$f"
  done
  .venv/bin/python -c "import pywhispercpp.model" || { echo "whisper.cpp does not load"; exit 1; }
fi
echo "whisper.cpp: $(.venv/bin/pip show pywhispercpp 2>/dev/null | grep -i '^version')"

declare -A SHA256=(
  [tiny]=c2085835d3f50733e2ff6e4b41ae8a2b8d8110461e18821b09a15c40c42d1cca
  [base]=c577b9a86e7e048a0b7eada054f4dd79a56bbfa911fbdacf900ac5b567cbb7d9
  [small]=49c8fb02b65e6049d5fa6c04f81f53b867b5ec9540406812c643f177317f779f
)
mkdir -p state/stt/cpp
for size in ${@:-tiny base}; do
  sum=${SHA256[$size]:-}
  [[ -n "$sum" ]] || { echo "unknown model $size (tiny, base, small)"; exit 1; }
  model="state/stt/cpp/ggml-$size-q8_0.bin"
  if [[ -f "$model" ]] && echo "$sum  $model" | sha256sum -c --status; then
    echo "$size: already there ($model)"
    continue
  fi
  echo "$size: downloading..."
  curl -fsSL -o "$model.part" "https://huggingface.co/ggerganov/whisper.cpp/resolve/main/ggml-$size-q8_0.bin"
  echo "$sum  $model.part" | sha256sum -c --status || { rm -f "$model.part"; echo "$size: the checksum is wrong"; exit 1; }
  mv "$model.part" "$model"
  echo "$size: ready ($model)"
done
sync  # a power cut right after a download once left empty files
echo "Restart the companion: systemctl --user restart companion"
