#!/usr/bin/env bash
# Training your own wake phrase on the Pi (the panel's Train button): PyTorch (CPU build) and ONNX,
# into pi-companion/.venv. ~250 MB. The training data (~4 GB) is fetched by the first training.
#
#   tools/get_wake_train.sh
set -euo pipefail
cd "$(dirname "$0")/../pi-companion"
.venv/bin/pip install -q torch --index-url https://download.pytorch.org/whl/cpu
.venv/bin/pip install -q "onnx>=1.16"
.venv/bin/python -c "import torch, onnx; print('torch', torch.__version__, '/ onnx', onnx.__version__)"
sync
