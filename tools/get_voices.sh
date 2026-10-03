#!/usr/bin/env bash
# Download the Piper voices the companion can speak with into
# pi-companion/state/voices/ (kept across deploys). Run on the Pi.
#
#   tools/get_voices.sh            every voice in the catalogue (~1.6 GB)
#   tools/get_voices.sh ID ...     only these (e.g. en_US-ryan-medium)
#
# The list is companion/audio/voices.py; voices already there are skipped.
set -euo pipefail
cd "$(dirname "$0")/../pi-companion"
.venv/bin/python -m companion.audio.voices download "${@:-all}"
sync  # a power cut right after a download once left empty files
