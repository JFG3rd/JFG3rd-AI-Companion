#!/usr/bin/env bash
# Eye contact (M9 slice 2): the face detector for the Pi. Run on the Pi, after tools/pi_setup.sh.
#  - installs OpenCV (opencv-python-headless, the optional extra "vision") into pi-companion/.venv;
#  - downloads OpenCV's YuNet face detection model (OpenCV model zoo, MIT licence, ~230 KB) into
#    pi-companion/models/ and checks its SHA-256 (the folder is not committed).
# Then restart the companion: systemctl --user restart companion
set -euo pipefail

TOOLS="$(cd "$(dirname "$0")" && pwd)"
cd "$TOOLS/../pi-companion"
[[ -x .venv/bin/pip ]] || { echo "no .venv: run tools/pi_setup.sh first"; exit 1; }
.venv/bin/pip install -e '.[vision]'

MODEL=models/face_detection_yunet_2023mar.onnx
URL=https://github.com/opencv/opencv_zoo/raw/main/models/face_detection_yunet/face_detection_yunet_2023mar.onnx
SHA256=8f2383e4dd3cfbb4553ea8718107fc0423210dc964f9f4280604804ed2552fa4
mkdir -p models
if [[ ! -f "$MODEL" ]] || ! echo "$SHA256  $MODEL" | sha256sum -c --status; then
  curl -fsSL -o "$MODEL.part" "$URL"
  echo "$SHA256  $MODEL.part" | sha256sum -c --status || { rm -f "$MODEL.part"; echo "the model's checksum is wrong"; exit 1; }
  mv "$MODEL.part" "$MODEL"
fi
echo "Face detection ready ($MODEL). Restart the companion: systemctl --user restart companion"
