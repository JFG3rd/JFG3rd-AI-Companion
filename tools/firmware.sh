#!/usr/bin/env zsh
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT_DIR"

usage() {
  cat <<'EOF'
Usage: tools/firmware.sh <command>

Commands:
  build          pio run -d stackchan-firmware -e cores3
  upload         pio run -d stackchan-firmware -e cores3 -t upload
  monitor        pio device monitor -d stackchan-firmware -e cores3
  test           pio test -d stackchan-firmware -e native
  clean          pio run -d stackchan-firmware -e cores3 -t clean
  ota            STACKCHAN_OTA_HOST=... STACKCHAN_OTA_PASSWORD=... pio run -d stackchan-firmware -e cores3_ota -t upload
  help           show this message
EOF
}

cmd="${1:-help}"
case "$cmd" in
  build)
    pio run -d stackchan-firmware -e cores3
    ;;
  upload)
    pio run -d stackchan-firmware -e cores3 -t upload
    ;;
  monitor)
    pio device monitor -d stackchan-firmware -e cores3
    ;;
  test)
    pio test -d stackchan-firmware -e native
    ;;
  clean)
    pio run -d stackchan-firmware -e cores3 -t clean
    ;;
  ota)
    if [[ -z "${STACKCHAN_OTA_HOST:-}" || -z "${STACKCHAN_OTA_PASSWORD:-}" ]]; then
      echo "Missing STACKCHAN_OTA_HOST or STACKCHAN_OTA_PASSWORD" >&2
      echo "Example: STACKCHAN_OTA_HOST=192.168.1.50 STACKCHAN_OTA_PASSWORD=secret tools/firmware.sh ota" >&2
      exit 1
    fi
    pio run -d stackchan-firmware -e cores3_ota -t upload
    ;;
  help|-h|--help)
    usage
    ;;
  *)
    echo "Unknown command: $cmd" >&2
    usage >&2
    exit 1
    ;;
 esac
