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

Body display (ESP32-P4X, p4-body-firmware; P4_ENV defaults to esp32-p4x-evboard):
  p4-build       pio run -d p4-body-firmware -e $P4_ENV
  p4-upload      P4_PORT=/dev/cu.usbmodemXXXX: upload to that port (required: the head is usually on USB too)
  p4-monitor     P4_PORT=/dev/cu.usbmodemXXXX: serial monitor on that port
  p4-test        pio test -d p4-body-firmware -e native
  p4-ports       list connected boards and their ports
  p4-clean       pio run -d p4-body-firmware -e $P4_ENV -t clean
  help           show this message
EOF
}

cmd="${1:-help}"
P4_ENV="${P4_ENV:-esp32-p4x-evboard}"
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
  p4-build)
    pio run -d p4-body-firmware -e "$P4_ENV"
    ;;
  p4-upload|p4-monitor)
    if [[ -z "${P4_PORT:-}" ]]; then
      echo "Set P4_PORT (see: tools/firmware.sh p4-ports). Example: P4_PORT=/dev/cu.usbmodem2101 tools/firmware.sh $cmd" >&2
      exit 1
    fi
    if [[ "$cmd" == p4-upload ]]; then
      pio run -d p4-body-firmware -e "$P4_ENV" -t upload --upload-port "$P4_PORT"
    else
      pio device monitor -d p4-body-firmware -e "$P4_ENV" --port "$P4_PORT"
    fi
    ;;
  p4-test)
    pio test -d p4-body-firmware -e native
    ;;
  p4-ports)
    python3 p4-body-firmware/tools/list_p4_ports.py
    ;;
  p4-clean)
    pio run -d p4-body-firmware -e "$P4_ENV" -t clean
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
