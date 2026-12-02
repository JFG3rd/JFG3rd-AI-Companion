#!/usr/bin/env bash
# The font for the cards the Pi draws for the body (the weather card): DejaVu Sans, with
# umlauts and the degree sign. Installed into pi-companion/state/fonts/ without root (the
# Debian package is downloaded and unpacked, not installed). Run on the Pi.
#
#   tools/get_fonts.sh
#
# With root, `sudo apt install fonts-dejavu-core` does the same (the companion looks there first).
set -euo pipefail
cd "$(dirname "$0")/../pi-companion"
dest="$PWD/state/fonts"
mkdir -p "$dest"
if [[ -f "$dest/DejaVuSans.ttf" ]]; then
  echo "already there: $dest/DejaVuSans.ttf"
  exit 0
fi
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
(cd "$tmp" && apt-get download fonts-dejavu-core >/dev/null)
dpkg-deb -x "$tmp"/fonts-dejavu-core_*.deb "$tmp/x"
cp "$tmp"/x/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf "$tmp"/x/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf "$dest/"
echo "installed: $dest/DejaVuSans.ttf, DejaVuSans-Bold.ttf"
