# Components

Most of this firmware's hardware plumbing comes from
[SpectraLab-P4](https://github.com/JFG3rd/SpectraLab-P4) by the same author,
Apache-2.0, hardware-verified on both the ESP32-P4-Function-EV-Board v1.5.2 and
the ESP32-P4X-Function-EV-Board v1.6.

**Source revision:** SpectraLab-P4 commit `9cf65716609458b1db1e7217d2bf0db9c009f247`
(v1.3.2-15, committed state only; local uncommitted edits were not copied).
Each copied file says so in its header.

| Here | From SpectraLab-P4 | Changes |
|---|---|---|
| `net_mgr/` | `components/net_mgr` | AP SSID, AP password, mDNS host and instance prefixes are Kconfig options (`StackChan-Body-XXXX`, `SB-…`, `stackchan-body-xxxx.local`); "analyzer" wording |
| `display_hw/` | `components/display_ui/src/display_init.c`, `touch_gesture.c` | `display_hw_init()` takes a rotation (LVGL software rotation for 90/180/270, since the EK79007 has no hardware `swap_xy`); QR-scan touch suspension removed; C++ guards |
| `panel_button/` | `components/panel_button` | Key roles renamed to Talk / Privacy; missing `panel_button_set_long_cb()` stub for the disabled build added |
| `web_server/` | `components/web_server` | Cut to the Wi-Fi portal, network, time and reboot endpoints; `/api/status` and `/api/settings` are filled by the app through callbacks; analyzer, calibration, file and screenshot endpoints removed |
| `settings_mgr/` | pattern of `components/settings_mgr` | New and much smaller: one NVS blob (Pi host/port, rotation, brightness, status bar), size/version check, sanitize on load and save |

Also from SpectraLab-P4: `partitions.csv`, the per-board `sdkconfig.<env>`
files (then trimmed by the build), `sdkconfig.defaults` (reduced), `web/`
(`style.css`, `app.js`, `wifi-setup.html`; `index.html` is new) and
`tools/check_chip_rev.py`, `fix_openocd_upload.py`, `list_p4_ports.py`,
`gen_web_assets.py` (now run automatically by the build).

Not copied: the DSP, audio source, AGC, spectrum/settings/file screens, QR
scan, screenshots, SD card handling and the splash.

**The camera (2026-12-04):** `src/Camera.cpp` follows SpectraLab-P4's
`components/qr_scan` (esp_video init with the ISP device, the V4L2 format and
mmap setup; not quirc, not the pad reclaim: the bus is shared now);
`tools/generate_esp_ipa_config.py` and the esp_ipa strip in `CMakeLists.txt`
are copied; esp_video / esp_cam_sensor 2.3.0 and esp_ipa 2.2.0 as there.

**Written here:** `board_i2c/` (the shared i2c_master bus), `es8311/`
(espressif/es8311 1.0.0, Apache-2.0, register I/O moved to the shared bus),
`speexdsp/` (xiph, BSD; see its README).

The hardware gotchas that cost SpectraLab debugging sessions and still apply
here are summarised in `../CLAUDE.md`.
