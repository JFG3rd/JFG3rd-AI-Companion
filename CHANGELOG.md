# Changelog

All notable changes to this project. Format: [Keep a Changelog](https://keepachangelog.com/en/1.1.0/).
Protocol changes are always listed explicitly.

## [Unreleased]

### Added
- Head: an optional fixed Wi-Fi address (`WIFI_STATIC_IP`, `WIFI_GATEWAY`, `WIFI_NETMASK`, `WIFI_DNS` in `secrets.h`; empty = DHCP, an invalid address falls back to DHCP with a warning). Older `secrets.h` files keep building (`Credentials.h` defaults). Verified on the unit. The body already had a fixed address per saved network.
- `tools/pi_setup.sh --service`: runs the companion at boot on the Pi as a systemd user service (`tools/companion.service`, restart on failure, lingering enabled), with the control-panel password generated once into `~/.config/companion.env` (mode 600, never in the repo). The companion now runs on the Raspberry Pi instead of the Mac: installed offline from downloaded packages, 133 tests pass there, and after a Pi reboot the service and both devices come back on their own. Both devices find the Pi by its mDNS name (`<pi-hostname>.local`), verified on the head and the body. UsersManual: what to do when the Pi has no internet (a fixed gateway from another network) and how to install offline.
- **Feminine looks.** New `body_style` message (Pi → body, acked, saved in NVS): `figure` (neutral, masculine, feminine: waist and hip widths), `outfit` (pants; skirt with legs in skin colour; dress in the top colour), `top` and `bottom` colours, `reset`. `face_style` gains `lashes` (strokes at the eyes' outer corners) and `lips` (the mouth in its own colour, drawn fuller). The body's screen background now follows the face's `background`. Console `body figure|outfit NAME`, `body top|bottom #RRGGBB`, `body look reset`, `face lashes on|off`, `face lips #RRGGBB`. Control panel: figure/outfit/colour controls, lashes and lips, and a *Looks* card with combined face + body looks across skin tones and hairstyles, including teal scrubs. Schema and example. Tests: +1 protocol, +2 Pi (Pi 133). Verified on both devices.
- **Face shapes, hairstyles and nose shapes**, and the body follows the skin colour. `face_style` gains `background`, `hair_color`, `shape` (full, oval, round, square), `hair` (none, short, bangs, long, bun, spiky) and a named `nose` (button, dot, triangle, round, none; booleans still accepted). The head draws the shape and hair once per style change into a PSRAM background layer and copies it into each frame (~39 ms). The Pi also sends the skin colour to the body, whose hands and neck follow it (very dark colours keep the grey robot hands), saved in its NVS. Console `face shape|hair|nose NAME`, `face background|hair-color #RRGGBB`; panel selectors and five presets.
- **Eyebrows, a nose and configurable face colours** on the head. Brows follow every emotion (raised for surprise, inner ends down for angry and up for sad, one raised for curious, the thinking side up), eased with the eyes. New `face_style` message (Pi → head): face, eye, pupil and feature colours as `#RRGGBB`, brows and nose on/off, reset; partial updates; saved in the head's NVS. Console `face color|eyes|pupils|features #RRGGBB`, `face brows|nose on|off`, `face reset`; control panel colour pickers and presets; ready for voice. Tests: +2 protocol, +1 face, +4 Pi (head 87, Pi 130).
- Body display: a keycap LED self-test at boot (red, green, blue), a log line for every LED colour change and a warning when an LED write fails, after the LEDs once stayed dark until a restart.
- **`thinking` gesture:** the head turns about 15° toward where the thinking eyes look (up and to the robot's left), lingers, then returns; played by `emotion thinking` and by `gesture thinking` (console, panel). The body keeps its pose. Protocol: `thinking` added to the gesture names and schema. +1 motion test, +protocol and Pi parsing checks.
- **`angry` emotion and the `tantrum` gesture** (protocol: `angry` added to `emotion`, `gesture` implemented with `name: tantrum` and `intensity`; schema and examples). Head: the face frowns with the inner lid corners pulled down; the tantrum shakes "no" a few times, then looks up at the ceiling with the eyes rolled up (the only move allowed past the everyday pitch limit: `MotionController` gains keyframe gestures as the `Gesture` owner with their own limits, returns to the start pose, and a command mid-gesture returns there first). Body: an angry pose and a "huff" (arms jerk up, heart flashes red and races). `angry` ≥ 0.85 plays the tantrum on both devices; `gesture tantrum [I]` plays it on its own (console, panel buttons). Tests: +4 motion, +1 protocol, +1 body, +3 Pi.
- Head OTA verified on the unit (the tantrum firmware went over Wi-Fi).
- **Basic face on the head** (Milestone 3, started early): the face replaces the status screen as the default (a tap shows the status screen for 10 s; always during OTA). `ExpressionMixer` turns the eight emotions and their intensity into eye and mouth parameters, eased per parameter (surprise opens fast, sleepiness is slow); `BlinkEngine` blinks irregularly, sometimes twice, slower when sleepy; `IdleGaze` glances when nothing steers the eyes; `FaceEngine` draws anti-aliased eyes with pupils and highlights, lid tilt, squint and a curved mouth into a PSRAM sprite and pushes only changed frames. The head now handles `emotion` (and blinks on a change); the pupils follow `look`. Capability `face_basic`. 13 native tests (78 on the head in total).
- `body rotate 0|90|180|270` (console and control panel): sets the body display's orientation through its settings API and restarts it to apply. Verified on the P4X. 4 new tests (120 in total).
- **Control panel** on the Pi (`http://<pi>:8080/`, `companion/web/`): emotions, head sliders and gaze pad behind a safety switch, auto/self-test/diagnostics, body cards, live state of both devices, radar plot and a free console. Runs the console's command lines through the same `CommandRunner`; pushes state every 0.5 s. HTTP Basic auth (password from `web.password`/`COMPANION_WEB__PASSWORD`, or a random one logged at start) plus a session token for its WebSocket. No new dependencies. 5 new tests (116 in total).
- **Multi-device Pi server (Milestone 1.2, Slice A).** The StackChan head and the new ESP32-P4 body display share one WebSocket path; `DeviceServer` keeps one session per role, broadcasts emotions and correlates requests per device. New console commands `devices`, `emotion NAME [I]`, `body show|clear|status`, `ping [head|body|all]`. Body simulator `tools/fake_body.py` (`fake-body`). 47 new tests (110 in total).
- **Protocol:** optional `role` in `hello` (missing = head) and `hello_ack`; `emotion` implemented (broadcast); new `display_show`, `display_clear` (Pi → body) and `body_state`, `touch`, `button`, `privacy` (body → Pi), with schemas and examples. One session per role replaces the single-session rule; a connection without `hello` is closed after `hello_timeout_s`. The Pi refuses to send messages the firmware would drop (≥ 1024 bytes).
- **Body display firmware (Milestone 1.2, Slice C): `p4-body-firmware/`.** ESP-IDF 5.5.4 project (pioarduino 55.03.39) for the ESP32-P4X-Function-EV-Board v1.6 (`esp32-p4x-evboard`, esptool upload) and the v1.5.2 (`esp32-p4-evboard`). Copied from SpectraLab-P4 commit 9cf6571 with provenance: `net_mgr` (Wi-Fi via the C6, setup AP `StackChan-Body-XXXX`, mDNS `stackchan-body-xxxx.local`), display and multi-touch bring-up with a rotation setting, keycaps (Talk: click, 2 s hold = restart; Privacy: toggle, red LED), a cut-down device console (status, Wi-Fi setup, Pi address, rotation, brightness), chip-revision upload guard and port lister. New: `PiLink` (WebSocket client task with backoff), a non-blocking `App` (hello with `role: "body"`, emotions, text cards with ttl, touch hit-testing, button/privacy events, `body_state` at 1 Hz, ping RTT), `BodyView`/`CardView`/`StatusOverlay`, local LED status, and `lib/BodyModel` (mood → pose with easing, heartbeat, breathing, layout for both orientations) with 25 native tests. Both envs build; not yet flashed.
- **Shared firmware protocol library (Milestone 1.2, Slice B).** `Protocol` and `Timing` moved from `stackchan-firmware/lib/` to `shared/firmware/` (`lib_extra_dirs`) for the head and the body firmware. The C++ protocol now parses `emotion` (clamped intensity, default 0.7), `display_clear` and `display_show` (card read with `parseDisplayCard()`; oversize fields are refused, never truncated; unknown kinds map to `unsupported_card`), sends an optional `role` in `hello`, and encodes `body_state`, `touch`, `button` and `privacy`. 13 new native tests (57 in total).

### Added
- **Radar on the body display (optional).** With the ESP32-P4X the LD2450 is wired to its J1 header (GPIO4/5, 5V, GND) instead of the head's PORT.C, so no radar cable runs through the servo joints. The body's `RadarBridge` checks each frame and forwards it unchanged over UDP to the head, which subscribes by broadcast every 2 s (new `shared/firmware/RadarLink`, 8 native tests). The head reads both sources at once and uses whichever delivers (its own UART wins), with loss/late/restart counts in its log. The LD2450 parser moved to `shared/firmware/LD2450`. Verified: 11.9 frames/s, 0 lost. The Pi is not in the path and unchanged.
- Planned audio output: TTS streamed to the body display's 3 W speaker (M4), recorded in ROADMAP, ARCHITECTURE, PROTOCOL and HARDWARE (option D).

### Fixed
- Head face: the pupils moved the wrong way horizontally (a gaze to the robot's left moved them to the screen's left, which is the robot's right, as the face looks at the viewer), so on the gaze pad the eyes looked opposite to the head.
- Head face frames took ~57 ms (full-screen PSRAM sprite), blocking the main loop during expression changes; the face now uses a face-area sprite in internal RAM: ≤ 28 ms per frame.
- Head: the yaw sign was inverted (`head 30` turned to the robot's left); `HEAD_YAW_BSP_SIGN` is now +1, verified on hardware. Neutral pitch 10° → 0° (10° looked tilted up). HARDWARE's BSP direction note corrected.
- Body display: the screen-right arm's line was clipped short of its hand; empty space beside the body was reported as `arm_right` (hit test now follows the arms' current pose); privacy mode now survives a restart (NVS).
- Pi: a device dropping while a request was still being sent left "Future exception was never retrieved" in the log.
- `list_p4_ports.py` labelled the head's ESP32-S3 as a P4.
- Body display: portrait (rotation 90/270) boot-looped because the rotation buffer starved the Wi-Fi driver of internal DMA memory; rotated display buffers now live in PSRAM, and a boot-loop guard falls back to landscape after two early crashes.

### Changed
- Body display: a bolder figure next to the head: a blue shirt with a waist (drawn as a polygon, since rectangles cannot taper), navy pants flaring to the hips with two legs, a belt with a yellow buckle, red sneakers, sleeves, light-grey robot hands and neck. Touching the pants, legs or shoes counts as `torso`. 5–6 ms per frame at rest, 9 ms average while moving.
- Body display (Slice D bring-up on the P4X): status bar at the bottom; body fixed top left under the head (thinner, neck at the top edge), cards to its right, long texts full screen with the body hidden; card text in 24 px; frame-time measurement (log and `/api/status`); setup panel says the password uses the digit zero; LVGL 9.6 flag setters instead of the deprecated calls.
- PROTOCOL: a `talk` long press restarts the body and is not sent; `display_clear` is acked `ok:true` even with no matching card; the body answers head-only commands with `unsupported`.
- Docs for the body display: HARDWARE (board variants and identification, ports, LCD and power, keycap wiring and LED colours, pins to avoid, bring-up checklist and log), ARCHITECTURE (body firmware modules and tasks, interconnects), README (quick start, layout, third-party components), UsersManual (body setup, keycaps, PlatformIO Core 6.1.x note), NOTICE (SpectraLab-P4 attribution). The VS Code workspace, tasks and `tools/firmware.sh` cover the body firmware.
- **Project renamed to JFG3rd-AI-Companion** (GitHub repo, local folder, workspace file `JFG3rd-AI-Companion.code-workspace`, docs). It now covers more than StackChan: the head, the ESP32-P4X body display and the Pi. `tools/deploy_pi.sh` defaults to `~/JFG3rd-AI-Companion` on the Pi. Code names (`stackchan-firmware`, the `companion` package, device ids) are unchanged; historical plans in `docs/plan/` keep the old name.
- License changed from MIT to Apache-2.0 (`LICENSE`, new `NOTICE`, `license` in `pi-companion/pyproject.toml`).
- ROADMAP now mirrors the 12 milestones of the complete project plan (M2 is the Spatial Attention Engine, M4 is the speech foundation, M9–M12 cover camera/identity, speaker ID/multimodal, tools/MCP and reliability). Milestone references in ARCHITECTURE, PROTOCOL and Pi package docstrings updated to match.
- Removed the duplicate root `platformio.ini`; `stackchan-firmware/platformio.ini` is the only firmware config. `tools/firmware.sh` and VS Code tasks use `pio ... -d stackchan-firmware`.
- Planning documents moved to `docs/plan/`.
- HARDWARE: the LD2450 is mounted on the fixed body/base (body-frame coordinates).
- ARCHITECTURE latency budget tightened: end of speech → first audio < 1.0 s target (< 0.7 s stretch, 1.5 s hard ceiling), with per-stage targets and strategy.
- ROADMAP M3: expressive-eyes goal and a desktop face simulator.
- HARDWARE: detailed LD2450 wiring (PORT.C location on the head with official images, LD2450 socket/header pinout and pitches, connector mismatch, wire-by-wire mapping, cable routing across the servo joints).
- HARDWARE: our LD2450 V1.1 unit's supplied cable, verified from the silkscreen (black = 5V, red = RX, white = TX, yellow = GND; 2.54 mm female Dupont ends), with photos in `docs/wiring/`, a full colour-to-colour wiring table and bring-up step 0.
- Docs: recommend Seeed Studio Grove cables (with purchase links) for all CoreS3 port connections: LD2450 cable choice and assembly steps (HARDWARE), physical interconnects section (ARCHITECTURE), cable row and wiring warning (README).
- README opens with the story of why the project exists; the former technical section is now "Design approach".
- ARCHITECTURE "Web interfaces": standalone StackChan device console (logs, settings, calibration, OTA; works without the Pi or internet) and the Pi companion website (transcripts, images, settings). ROADMAP gains Milestone 1.1 for the device console.

### Fixed
- README PlatformIO badge URL (shields.io returned "badge not found"); added a license badge.

## [0.1.0] - 2026-09-23

Milestone 1 (hardware foundation). The software builds and passes its tests.
**Hardware behaviour is not yet physically verified.**

### Added
- Repository skeleton: `stackchan-firmware/` (PlatformIO), `pi-companion/` (Python), `shared/protocol/`, `docs/`, `tools/`, VS Code config.
- Docs: README, ARCHITECTURE, HARDWARE (wiring, pin ownership, BSP facts, bring-up checklist), PROTOCOL, ROADMAP.
- Firmware:
  - pioarduino platform (Arduino-ESP32 3.3.11) with StackChan-BSP pinned at `8d4d6fc`.
  - `LD2450Parser` (host-testable) and `RadarTracker` on PORT.C (G18 RX / G17 TX, 256000 8N1), with radar diagnostics.
  - `MotionController` with `MotionOwner` (AUTO_TRACK / MANUAL_GAZE / MANUAL_HEAD / CALIBRATION, GESTURE reserved), soft limits, dead zone, rate limit, and a non-blocking self-test (off at boot by default).
  - `GazeController` seam (M1 placeholder mapping).
  - `WebSocketBridge`: Wi-Fi, WebSocket client and ArduinoOTA in a core-0 task, with exponential reconnect backoff.
  - `StatusView` engineering screen with a 3-target radar plot.
  - Environments `cores3`, `cores3_ota` and `native`, with 44 native unit tests.
- Pi backend:
  - WebSocket server with a single-session policy and request/ack correlation.
  - Telemetry state, a development CLI, latency tracker (JSONL + p50/p95), and config with environment overrides.
  - Simulated StackChan and 63 pytest tests, including JSON Schema validation.
- Protocol v1: `hello`, `hello_ack`, `presence`, `state`, `diag`, `ack`, `look`, `head`, `auto`, `selftest`, `get_diag`, `ping`, `pong`. Reserved: `emotion`, `gesture`, `speech`, `mouth`, `audio_*`.

### Notes
- The LD2450 UART direction follows the CoreS3 documentation (G17 = TX, G18 = RX). The original project brief had RX/TX reversed.
- StackChan-BSP defaults "auto torque release" and "auto angle sync" are disabled so that `MotionController` is the only motion authority.
