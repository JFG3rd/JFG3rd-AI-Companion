#!/usr/bin/env bash
# The wake phrase (listening mode "wake"): openWakeWord and its models, into
# pi-companion/state/wake/. Run on the Pi.
#
#   tools/get_wake_models.sh                 the shared models and hey_jarvis (the stand-in phrase)
#   tools/get_wake_models.sh hey_mycroft     another of openWakeWord's phrases
#
# openWakeWord is installed without its dependencies: it lists tflite-runtime,
# which has no build for Python 3.13 on ARM, and the companion uses its ONNX
# models (onnxruntime comes with the voices) instead. Its own download helper
# fetched broken files (2026-12-01), so the models come from its GitHub release.
set -euo pipefail
cd "$(dirname "$0")/../pi-companion"
.venv/bin/pip install -q --no-deps "openwakeword>=0.6,<0.7"
.venv/bin/pip install -q --only-binary=:all: requests tqdm scipy "scikit-learn>=1,<2"
mkdir -p state/wake
RELEASE=https://github.com/dscripka/openWakeWord/releases/download/v0.5.1
for f in melspectrogram.onnx embedding_model.onnx "${@:-hey_jarvis}"; do
  [[ "$f" == *.onnx ]] || f="${f}_v0.1.onnx"
  if [[ -s "state/wake/$f" && $(stat -c %s "state/wake/$f") -gt 10000 ]]; then
    echo "$f: already there"
    continue
  fi
  curl -sSfL -o "state/wake/$f.tmp" "$RELEASE/$f"
  mv "state/wake/$f.tmp" "state/wake/$f"
  echo "$f: ready"
done
sync
