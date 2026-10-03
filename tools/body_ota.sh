#!/usr/bin/env bash
# Build the body firmware and install it over Wi-Fi (no USB cable).
#
#   tools/body_ota.sh <body-address>      e.g. stackchan-body-xxxx.local or its IP
#   BODY_OTA_HOST=<address> tools/body_ota.sh
#
# The password is OTA_PASSWORD from p4-body-firmware/include/secrets.h (gitignored).
# If the new firmware does not reach Wi-Fi within 90 s, the body rolls back.
# The bootloader is never updated this way: that one change needs USB.
set -euo pipefail

HOST="${1:-${BODY_OTA_HOST:-}}"
[[ -n "$HOST" ]] || { echo "usage: $0 <body-address>  (or set BODY_OTA_HOST)" >&2; exit 2; }
FW="$(cd "$(dirname "$0")/../p4-body-firmware" && pwd)"
ENV=esp32-p4x-evboard

PASS="$(sed -nE 's/^#define[[:space:]]+OTA_PASSWORD[[:space:]]+"([^"]*)".*/\1/p' "$FW/include/secrets.h" 2>/dev/null || true)"
[[ -n "$PASS" ]] || { echo "no OTA_PASSWORD in $FW/include/secrets.h" >&2; exit 1; }

(cd "$FW" && pio run -e "$ENV")
BIN="$FW/.pio/build/$ENV/firmware.bin"

echo "installing $(($(stat -f%z "$BIN") / 1024)) KB on $HOST ..."
# The password goes in a header read from stdin, so it never appears in the process list.
printf 'X-OTA-Password: %s\n' "$PASS" | curl --fail-with-body -sS --max-time 180 \
  -H @- -H "Content-Type: application/octet-stream" --data-binary @"$BIN" "http://$HOST/api/ota"
echo

echo "waiting for the body to come back ..."
for _ in $(seq 1 60); do
  sleep 2
  if STATUS="$(curl -s --max-time 2 "http://$HOST/api/status")" && [[ -n "$STATUS" ]]; then
    python3 -c 'import json,sys; s=json.loads(sys.argv[1]); print("back:", s["version"], s.get("app_slot",""), "built", s.get("built",""))' "$STATUS"
    exit 0
  fi
done
echo "the body did not answer within 2 minutes" >&2
exit 1
