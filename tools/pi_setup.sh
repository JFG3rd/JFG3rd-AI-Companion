#!/usr/bin/env bash
# One-time setup on the Raspberry Pi (Raspberry Pi OS Bookworm or newer, Python >= 3.11).
# Creates pi-companion/.venv and installs the package with its dev tools.
#
#   tools/pi_setup.sh             install only
#   tools/pi_setup.sh --service   also start the companion at boot (systemd user unit)
set -euo pipefail

SERVICE=0
[[ "${1:-}" == "--service" ]] && SERVICE=1

TOOLS="$(cd "$(dirname "$0")" && pwd)"
cd "$TOOLS/../pi-companion"
python3 - <<'PY'
import sys
if sys.version_info < (3, 11):
    sys.exit(f"Python 3.11+ required, found {sys.version.split()[0]}")
PY
python3 -m venv .venv
.venv/bin/pip install --upgrade pip
.venv/bin/pip install -e '.[dev]'
"$TOOLS/get_fonts.sh" || echo "no card font (umlauts on cards): run tools/get_fonts.sh later"
echo
echo "Setup complete."

if [[ "$SERVICE" == 0 ]]; then
  echo "Start the backend with:"
  echo "  cd $(pwd) && .venv/bin/companion"
  echo "Or start it at boot: $TOOLS/pi_setup.sh --service"
  exit 0
fi

# The control-panel password: generated once, kept only on the Pi.
ENV_FILE="$HOME/.config/companion.env"
mkdir -p "$HOME/.config/systemd/user"
if [[ ! -f "$ENV_FILE" ]]; then
  umask 077
  # tr dies of SIGPIPE once head has its 12 characters; with pipefail that would end the script.
  PASSWORD="$(LC_ALL=C tr -dc 'A-Za-z0-9' </dev/urandom | head -c 12 || true)"
  echo "COMPANION_WEB__PASSWORD=$PASSWORD" >"$ENV_FILE"
  echo "Control panel password (saved in $ENV_FILE): $PASSWORD"
fi
chmod 600 "$ENV_FILE"

cp "$TOOLS/companion.service" "$HOME/.config/systemd/user/companion.service"
systemctl --user daemon-reload
systemctl --user enable --now companion
# Run the user unit at boot, without anyone logged in.
if ! loginctl show-user "$USER" -p Linger 2>/dev/null | grep -q '=yes'; then
  sudo loginctl enable-linger "$USER"
fi
echo
echo "The companion now starts at boot."
echo "  systemctl --user status companion"
echo "  journalctl --user -u companion -f"
