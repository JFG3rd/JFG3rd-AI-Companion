#!/usr/bin/env bash
# The Pi swap (M12, 2026-12-05): the companion's SD card moves from the Pironman 5 robot Pi to the Pi 5
# with the Hailo HAT+ (and Scrypted's SD card + 1 TB NVMe go the other way).
#
# Run ON THE COMPANION'S PI, with sudo:
#   sudo tools/pi_swap.sh prepare   # just before shutting down in the Pironman 5: the HAT's PCIe line in,
#                                   # the Pironman overlays out, its service off (config.txt kept as .pironman)
#   sudo tools/pi_swap.sh hailo     # after the first start on the Hailo Pi: hailo-all, then reboot
#   sudo tools/pi_swap.sh undo      # going back to the Pironman 5: the original config.txt, its service on
#   tools/pi_swap.sh check          # what this board and card have now (no sudo)
set -euo pipefail

CFG=/boot/firmware/config.txt
KEEP=$CFG.pironman
HAT_LINE='dtoverlay=pciex1-compat-pi5,no-mip,mmio-hi'  # as on the Hailo Pi's own card (its PCIe switch)

need_root() { [ "$(id -u)" = 0 ] || { echo "run with sudo" >&2; exit 1; }; }

case "${1:-}" in
  prepare)
    need_root
    [ -e "$KEEP" ] || cp "$CFG" "$KEEP"
    sed -i -E 's/^(dtoverlay=sunfounder-(pironman5|pipower5))$/#pi-swap# \1/' "$CFG"
    if ! grep -q "^$HAT_LINE" "$CFG"; then
      printf '\n[all]\n# The Hailo HAT+ (PCIe switch: Hailo + NVMe slot); added by tools/pi_swap.sh\n%s\n' \
        "$HAT_LINE" >> "$CFG"
    fi
    systemctl disable pironman5.service 2>/dev/null || true
    sync
    echo "config.txt ready for the Hailo Pi (original kept as $KEEP); pironman5 disabled at the next start."
    echo "Now: sudo poweroff, then move the card."
    ;;
  hailo)
    need_root
    apt-get update
    apt-get install -y hailo-all
    sync
    echo "hailo-all installed: sudo reboot, then: hailortcli fw-control identify"
    ;;
  undo)
    need_root
    [ -e "$KEEP" ] || { echo "no $KEEP: nothing to undo" >&2; exit 1; }
    cp "$KEEP" "$CFG"
    systemctl enable pironman5.service 2>/dev/null || true
    sync
    echo "original config.txt back, pironman5 enabled: sudo poweroff, then move the card back."
    ;;
  check)
    echo "board:    $(tr -d '\0' < /proc/device-tree/model), serial $(awk '/Serial/ {print $3}' /proc/cpuinfo)"
    echo "host:     $(hostname), $(hostname -I)"
    echo "mac:      $(cat /sys/class/net/eth0/address)"
    echo "root:     $(findmnt -n -o SOURCE /)"
    echo "pcie:"; lspci 2>/dev/null | sed 's/^/          /'
    echo "hailo:    $(ls /dev/hailo* 2>/dev/null || echo none)"
    echo "config:"; grep -E '^(#pi-swap# )?dtoverlay=(sunfounder|pciex1)' "$CFG" | sed 's/^/          /'
    echo "pironman5: $(systemctl is-enabled pironman5.service 2>/dev/null || echo absent)"
    echo "companion: $(systemctl --user is-active companion.service 2>/dev/null || echo '?')"
    echo "power:    $(vcgencmd get_throttled 2>/dev/null)"
    ;;
  *)
    sed -n '2,11p' "$0"
    exit 1
    ;;
esac
