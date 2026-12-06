# CLAUDE.md: p4-body-firmware

Body display of the JFG3rd AI Companion: ESP32-P4X-Function-EV-Board v1.6 (7" 1024×600 MIPI-DSI,
GT911 touch, 2 Grove-Mech keycaps, Wi-Fi via the on-board ESP32-C6). ESP-IDF 5.5.6 through PlatformIO
(pioarduino 55.03.313, the same release as the head). Hardware plumbing comes from SpectraLab-P4; see `components/README.md`.

## Build / flash / test

```bash
pio run -e esp32-p4x-evboard                                  # the body board (chip rev v3.x)
pio run -e esp32-p4-evboard                                   # v1.5.2 board (rev v1.x), keeps building
pio run -e esp32-p4x-evboard -t upload --upload-port <port>   # ALWAYS name the port: the head is on USB too
pio device monitor -e esp32-p4x-evboard --port <port>
../tools/body_ota.sh <body-address>                            # over Wi-Fi: build + upload (OTA_PASSWORD in include/secrets.h)
pio test -e native                                            # lib/BodyModel + protocol ordering, no hardware
python3 tools/list_p4_ports.py                                # which USB port is which board (resets each board it probes)
```

- **PlatformIO Core 6.2.0 with pioarduino 55.03.313** (2026-12-06). The Core and the platform move together
  (the platform's `platform.json` names the Core it needs and brings its SCons); a mismatched pair fails
  with `No module named 'SCons.Tool.FortranCommon'`. After a platform change check the bootloader size,
  the `esp_ipa` link (gotcha 11) and that `esp_hosted` stayed at 2.12.9, and take a camera picture on the
  unit: IDF 5.5.6 broke esp_video 2.3.0 (every STREAMON: `failed to configure format conversion`) with a
  clean build; esp_video 2.6.0 / esp_cam_sensor 2.7.0 / esp_ipa 2.5.0 fixed it (2026-12-06). How to update: UsersManual,
  *PlatformIO versions*.
- OTA rollback is on: a new image is marked valid only once it reaches Wi-Fi (`App::pollNetwork`, 90 s).
  Bootloader changes still need USB; keep the bootloader below 0x6000 (22.3 KB with rollback).
- `tools/check_chip_rev.py` guards every upload; don't remove it. Never set `upload_protocol` to
  esp-builtin/OpenOCD for the P4X env.
- `sdkconfig.<env>` is what compiles. `sdkconfig.defaults` only seeds keys missing from it, so change
  existing keys in both env files. Revision keys (`ESP32P4_SELECTS_REV_LESS_V3`, `ESP32P4_REV_MIN_*`) live
  only in the env files.
- `web/` is baked into `components/web_server/src/web_assets.c` by `tools/gen_web_assets.py`, which runs
  before every build. A new page needs an entry in its `ASSETS` list and a route in `web_server.c`
  (before the `/*` catch-all, which must stay last).

## Architecture

- `src/App` — one non-blocking task: Wi-Fi state → LEDs and Pi link, inbound messages, keys and touches
  (via a queue), `BodyModel`, rendering at 30 Hz, `body_state` at 1 Hz. Rendering takes the LVGL lock with
  a 10 ms timeout and skips the frame otherwise. The body animates with no Pi, Wi-Fi or display.
- `src/PiLink` — `esp_websocket_client` in its own task, ring buffers both ways, its own backoff
  (client auto-reconnect disabled). Also polls RSSI, because that is an RPC to the C6 that may block.
- `lib/BodyModel` — pure C++ (native tests): mood → pose with easing, heartbeat and breathing
  (`BodyModel`), the fixed layout (body top left under the head, cards beside it or full screen)
  and pose-aware hit-testing for both orientations (`BodyLayout`), card lifetime
  (`CardModel`), LED colours (`StatusLeds`).
- `src/AudioLink` — the `/audio` WebSocket (the microphone goes in 60 ms messages and pauses while the
  speaker plays: a send that waits on busy Wi-Fi holds the client's lock and stalls the speech coming in):
  speech into a PSRAM jitter buffer, played by its own task via
  `components/audio_io` (ES8311 + amp); volume (shared with the Pi), speaker mute, a pause for uploads.
  Keep big buffers off the task stacks: a failed send logs deep in the Wi-Fi stack (a 1.9 KB batch on the
  4 KB microphone stack panicked the body on every Wi-Fi drop); it logs its least free stack.
- `src/RadarBridge` — the LD2450 on J1 (UART1): frames checked and forwarded to the head over UDP, the
  latest kept for the plots; finds the radar's baud rate by itself; paused during an upload.
- `src/BodyView`, `CardView`, `StatusOverlay`, `MenuView` (full-screen menu on the top layer), `OtaView`
  (update screen), `RadarPlot` (live radar plot, in the menu and beside a `radar` card) — LVGL drawing; call
  only with the LVGL lock held. Menu widgets record changes in the LVGL task; the app takes them in render().
- `components/` — `net_mgr` (Wi-Fi, setup AP, mDNS, SNTP; fixed addresses per network, also preset from
  `secrets.h` `WIFI_STATIC_IPS` via `net_mgr_preset_network_ip`), `display_hw` (panel, touch, LVGL port),
  `panel_button` (keycaps), `settings_mgr` (NVS), `web_server` (device console, OTA upload with progress
  callbacks), `audio_io` (ES8311 codec, amp).
- Shared with the head: `../shared/firmware/Protocol` and `Timing` (`lib_extra_dirs`).

## Hardware gotchas (from SpectraLab-P4, still true here)

1. **P4X DSI clock:** `MIPI_DSI_PHY_CLK_SRC_DEFAULT` is the rev<3-only legacy source; on rev 3 the LL
   driver aborts in `esp_lcd_new_dsi_bus`. `display_init.c` selects per revision.
2. **LVGL memory:** `CONFIG_LV_USE_CLIB_MALLOC=y`. The builtin pool runs out and LVGL spins forever.
3. **GPIO26 backlight** is LEDC PWM. Never `gpio_reset`/force it, or brightness pins at 100 %.
4. **esp_hosted:** `esp_hosted_init()` before `esp_wifi_init()` (net_mgr does it). Use `ESP_MAC_BASE` for
   identity; the SoftAP MAC reads zeros on the radio-less P4.
5. **SDMMC slot 1 is the C6 link.** If an SD card is ever added, mount it on slot 0 and never call
   `bsp_sdcard_mount()`.
6. **httpd:** the default `max_uri_handlers` (8) silently drops routes; set explicitly. The wildcard
   matcher also stops query strings from 404ing.
7. **`EMBED_TXTFILES` is broken under PlatformIO**: hence generated C arrays for the web assets.
8. **Fonts:** LVGL's built-in Montserrat has ASCII, ° and the `LV_SYMBOL_*` icons only (umlauts showed as
   boxes). Use `body_font_NN` (`src/BodyFonts.h`): generated add-on fonts with umlauts, accents, €, quotes
   and dashes that fall back to the built-in font for the rest. `python3 tools/gen_fonts.py` regenerates
   `src/BodyFonts.c` (Pillow; commit the output); a new size also needs `CONFIG_LV_FONT_MONTSERRAT_NN`.
9. **Growing `body_settings_t`** changes the NVS blob size: the device boots on defaults once. Expected.
10. **The bootloader must stay below 0x6000 bytes** (partition table at 0x8000); WARN log level keeps it
    small.
11. **One I2C bus for touch, codec and camera** (GPIO 8/7): `components/board_i2c` owns it (`i2c_master`).
    Never call `bsp_i2c_init()` (the BSP's legacy driver on the same pads would take them from the camera
    and the codec). The GT911 uses `esp_lcd_new_panel_io_i2c_v2`, the vendored `components/es8311` its
    device, esp_video `init_sccb = false`. The camera (`src/Camera`) opens once and streams only per
    picture: after `STREAMOFF` queue the buffers again, or the next `DQBUF` waits forever (and a stream
    left running crashed the body during an OTA upload). The camera task has modes on one stream (photo, `aim` =
    the viewfinder, `live` = MJPEG clients). Every camera route needs the header `X-Camera-Key` (the Pi's
    `camera_key`, saved as NVS blob `camkey`, set with `web_server_set_camera_key()`), else 401; never log the
    key. The viewfinder and the live view are scaled by the PPA (output
    buffers in PSRAM, 128-byte aligned and sized); the MJPEG route is an async httpd request with its own
    task (a blocking handler would hold the one httpd task). The resolution modes come from the sensor's own
    detect function on a second SCCB handle, called **before** `esp_video_init` (afterwards its ID reads
    back wrong); a mode change happens only with the stream stopped (`REQBUFS 0`, `VIDIOC_S_SENSOR_FMT`,
    new buffers). New sensor modes need their `CONFIG_CAMERA_*` key in both env sdkconfigs. After a build, `grep esp_ipa_pipeline_get_config
    .pio/build/<env>/firmware.map` must come from `libespressif__esp_ipa.a(esp_video_ipa_config.c.obj)`.
12. **Keycap handlers** run in the button component's timer task: post to the app queue only, never
    block, never touch LVGL, or the 2 s restart hold stops working.
13. **Panel has no hardware `swap_xy`**: portrait is LVGL software rotation (`sw_rotate`); LVGL rotates
    touch coordinates itself. The fps cost is measured at bring-up.
14. **ESP-Hosted versions must match**: the C6 runs slave 2.12.9; keep `esp_hosted` at 2.12.9 in
    `src/idf_component.yml` unless the C6 is reflashed. Its SDIO receive mode must match too: the slave
    streams, so keep `ESP_HOSTED_SDIO_OPTIMIZATION_RX_STREAMING_MODE`. Any other mode builds fine and then
    asserts at every boot (`SDIO mode mismatch`), a restart loop until a USB flash. The streaming buffers
    come from PSRAM (`ESP_HOSTED_MEMPOOL_PREFER_SPIRAM`); in internal RAM an OTA upload ran it out.
15. **No one-byte (or two-byte) atomic read-modify-write with the top bit set**: GCC's subword
    `exchange` on this RISC-V builds the new value as `-1 << shift`, so `atomic<uint8_t>::exchange(0xFF)`
    also writes 0xFF into every byte above it in the same word (it wiped a neighbouring flag every 100 ms,
    2026-12-04). Flags written by one task and taken by another are `std::atomic<uint32_t>` (or `bool`
    cleared to `false`, which is safe).
16. **Logins and TLS (M1.4):** every route goes through `wa_guard` (`shared/firmware/WebAuth/webauth_httpd.c`,
    compiled by `components/web_server/CMakeLists.txt` itself; nothing in `src/` may include `webauth.h`, or
    PlatformIO builds it twice). New routes: add them to `s_routes`; routes with their own check (camera key,
    OTA password) go in `site_open_route`. HTTPS on 443 (`esp_https_server`, its certificate from `DeviceTrust`:
    the robot's when paired, else self-signed), port 80 redirects except in the setup AP. `DeviceTrust`
    (`shared/firmware/DeviceCert`) keeps the key, the pinned CA and the certificate (NVS `devkey`, `pica`,
    `devcert`); the links (`PiLink`, `AudioLink`, `CardFetcher`) go to the Pi's TLS port (`pi_port + 1`,
    name `pi-companion.local`) once paired, plain (pairing only) before. Secrets (`camera_key`, `auth_config`)
    are refused unless `_link.secure()`. mbedtls allocates in PSRAM (`CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC`).
17. **Internal RAM is the scarce thing** (2026-12-05): with the first M1.4 build only 18 KB stayed free; LVGL's
    small draw buffers and the audio then spilled into PSRAM (frames 4–5× slower, speech stuttering), and the
    hardware AES failed for lack of DMA memory (`mbedtls_ctr_drbg_seed returned -0x0001`, every TLS session
    refused). Big buffers go to PSRAM (`newPiCreds()`, `heap_caps_malloc(..., MALLOC_CAP_SPIRAM)`), never into
    class members or statics (the `App` object is internal); AES is software (`CONFIG_MBEDTLS_HARDWARE_AES` off).
    Check `free_heap` in `/api/status` after every change that adds a task or a buffer (~50 KB is healthy).

## Conventions

- Rates, timings and defaults live in `include/Config.h`; keycap pins in Kconfig; board pins in the BSP.
- Everything from outside is hostile: size-check before buffering, validate every field, never truncate
  a protocol message (drop and count it).
- Protocol changes go to `../shared/firmware/Protocol`, `../PROTOCOL.md` and the Pi together.
