# JFG3rd-AI-Companion

An AI companion robot: a StackChan head (M5Stack CoreS3), an ESP32-P4X body display with an LD2450
radar and a speaker, and a Raspberry Pi running the voice and, later, the conversation with Claude.

[![PlatformIO](https://img.shields.io/badge/PlatformIO-CoreS3%20%7C%20ESP32--S3-orange)](https://platformio.org/)
[![Python](https://img.shields.io/badge/Python-3.11%2B-3776AB)](https://www.python.org/)
[![Status](https://img.shields.io/badge/Status-M4%20speech%3A%20slice%20A%20done%2C%20listening%20next-blue)](ROADMAP.md)
[![License](https://img.shields.io/badge/License-Apache%202.0-blue)](LICENSE)

## Why this project exists

This project began as a personal engineering challenge while I was undergoing
treatment for acute myeloid leukemia (AML). During an extended hospital stay I
wanted to continue learning, solving problems and building something real: work
I could pick up and put down around treatment, and that would still be there
when I came back to it.

Engineering has always been one of the ways I make sense of complex problems,
and this project became an opportunity to keep learning while facing a very
different kind of challenge.

## What it is

An expressive desktop companion built on the M5Stack StackChan. It tracks you
with a 24 GHz radar, turns its eyes and head toward you, listens, talks through
Claude, and shows emotion on a procedural face. It is designed to feel alive
even while it is thinking.

## What is in this repo?

- **StackChan (ESP32-S3):** embodiment and reflexes, including the face, gaze, head motion, and radar tracking.
- **Body display (ESP32-P4X, Milestone 1.2):** a 7" touch screen under the head showing the body, its emotions and info cards, with two keycaps (Talk, Privacy). Firmware in `p4-body-firmware/`, built on [SpectraLab-P4](https://github.com/JFG3rd/SpectraLab-P4).
- **Raspberry Pi 5 (Python):** orchestration, speech, conversation, memory, and the Claude API integration.
- **Claude (Anthropic API):** cognition. It decides what to say and provides high-level intent without controlling servo angles.
- **HLK-LD2450:** reflexive spatial awareness of up to 3 people.

> **Status (2026-12-01):** Milestones 1, 1.2 and 1.3 are done and verified on the robot (only bring-up step 11, several people, and step 15, battery current, are open). Milestone 2: the head follows the nearest person, verified on the unit with the radar mounted upright; the radar is calibrated by walking a line. Milestone 3, the living face, is largely done. Milestone 4, slice A is done: the body speaks (Piper on the Pi, 24 voices in English and German, a voice per look, lip-sync on the head). The body has a full-screen menu and takes firmware updates over Wi-Fi with a progress screen. **Next: Milestone 4 slice B, listening (the body's mic, speech-to-text).** See [ROADMAP.md](ROADMAP.md), the [bring-up checklist](HARDWARE.md#hardware-bring-up-checklist) and the [user manual](UsersManual.md).

## Design approach

This repo combines a compact robot body with a local AI control layer:

- the firmware keeps the body responsive and hardware-local;
- the Pi backend handles orchestration, networking, and logs;
- the protocol contract is shared between the ESP32 and the Python side;
- the design is intentionally incremental so hardware, timing, and AI behavior can be validated step by step.

## Hardware

| Part | Notes |
|---|---|
| M5Stack StackChan (official body) + CoreS3 | 2 × SCS0009 serial servos (yaw/pitch), display, dual mic, speaker |
| HLK-LD2450 radar | On the fixed base, **upright** (the board on its short edge, antennas facing you; lying long side horizontal it measures almost no sideways position). Ours sits in a temporary mount beside the head. **With the body display:** on its J1 header (5V, GND, GPIO4 ← TX, GPIO5 → RX), frames forwarded to the head over UDP. **Without:** on CoreS3 **PORT.C** (LD2450 TX → **G18**, RX ← **G17**, 5 V, GND). The head handles both |
| [Seeed Studio Grove male-jumper cable](https://www.seeedstudio.com/Grove-4-pin-Male-Jumper-to-Grove-4-pin-Conversion-Cable-5-PCs-per-Pack.html) | Only for PORT.C: connects it to the radar's supplied cable, no soldering needed (on the body's J1 the supplied cable plugs in directly) |
| Raspberry Pi 5 | Same Wi-Fi network as the StackChan |

Wiring, pin ownership, power, and servo details are in [HARDWARE.md](HARDWARE.md).

> **Wiring the radar:** on the body's J1 header the radar's supplied cable plugs in directly; on the head's PORT.C use a Seeed Studio Grove cable (see [recommended cable](HARDWARE.md#recommended-cable-seeed-studio-grove)).
> The LD2450's supplied cable does **not** follow the Grove colours (its black wire is 5 V), so connect
> by function using the [wire-by-wire table](HARDWARE.md#wire-by-wire-mapping), never by colour.

## Architecture

```
LD2450 ─UART─► StackChan (radar → gaze → head, face, idle life)   ◄─ reflexes stay local
   (or LD2450 ─UART─► body display ─UDP─► StackChan: the radar wired to the body, same reflex loop)
                   ▲  presence/state/diag        │ look/head/auto/track, emotion, gesture, face, mouth
                   └──────── WebSocket (Wi-Fi) ───┘
               Raspberry Pi 5 (voices (Piper), later listening, conversation, memory, Claude; latency logs)
                   │  /audio WebSocket: speech to the body's speaker (later: the body's mic to the Pi)
                   ▼
               body display (speaker, mic, touch, keycaps, cards, menu)
```

See [ARCHITECTURE.md](ARCHITECTURE.md) for timing and data flows, and [PROTOCOL.md](PROTOCOL.md) for the messages.

## Current capabilities

- **LD2450 parsing:** frames decoded on the StackChan (all 3 targets), with diagnostics for frame rate, valid and invalid frames, resyncs, and frame age.
- **Status screen:** Wi-Fi, IP, Pi link and RTT, radar health, and the active target, plus a top-down plot of all targets.
- **Link to the Pi:** WebSocket client with exponential backoff, and presence telemetry at 5 Hz when occupied and 1 Hz when empty.
- **Head control:** single-owner motion (`AUTO_TRACK` / `MANUAL_GAZE` / `MANUAL_HEAD` / `CALIBRATION`). Servos stay still at boot, and the self-test runs only on command.
- **OTA updates:** the head over Wi-Fi via ArduinoOTA; the body over HTTP (`tools/body_ota.sh` or its page), with a progress screen and rollback if the new firmware can't reach Wi-Fi.
- **Head device console:** `http://<stackchan>.local/`, works without the Pi: status, Follow people and the face height, a live radar plot, the radar calibration, head buttons (back to following, look ahead, self-test, fall asleep), links to the body's page and the control panel.
- **Face:** nine emotions on springs (a surprise pops and settles), per-eye blinks with the odd wink, micro-saccades and glances, a blink rate and gaze pace that follow the mood, drowsy after 5 minutes alone and asleep after 15; looks with face shapes (including a robot helmet), hair, nose, colours, lashes, lips, width and height; `tantrum` and `thinking` gestures move the head. The face draws in its own task. `tools/face_gallery.sh` draws every emotion on the Mac.
- **Following people:** the calibrated radar, an attention that coasts through dropouts and ignores reflections, and eyes-first gaze (the head follows the eyes); switched on with `track on` or in the panel. Switching it on takes the head back from manual control (gaze pad, sliders), and manual control ends by itself 60 s after the last manual command.
- **Pi backend:** development console (`look`, `head`, `auto`, `selftest`, `diag`, `ping`, `status`, `latency`, `emotion`, `gesture`, `face …`, `body …`, `track …`, `radar cal …`, `say`, `voice …`, `volume`), latency logging to JSONL, and a control panel in the browser (`:8080`). Runs as a service that starts at boot.
- **Simulator:** a simulated StackChan for working without hardware.
- **Body display (M1.2):** on the ESP32-P4X: an animated body (neutral, feminine or masculine figure with pants, skirt or dress; a metal robot; a modern white companion robot on a stand), sized to fit the head and remembered per figure, that follows the emotions and the face's colours, text cards, touch, keycaps, a device console, landscape or portrait, and the radar forwarded to the head (the body finds the radar's baud rate by itself). The robot's voice plays on its speaker. A full-screen menu shows its status like the head's, a live radar plot, and has volume and brightness sliders, speaker mute, privacy and the radar calibration. Fixed addresses per Wi-Fi network come from its `secrets.h` (`WIFI_STATIC_IPS`).

Not yet implemented: a live face simulator window and faster face drawing (M3 leftovers),
listening and speech-to-text (M4 slice B), and Claude (M6). See [ROADMAP.md](ROADMAP.md).

## Quick start

### 1. Firmware (on your development machine)

Requirements: VS Code with the PlatformIO extension, or the `pio` CLI. PlatformIO
downloads the pinned toolchain and libraries itself.

```bash
cd stackchan-firmware
cp include/secrets.example.h include/secrets.h      # set WIFI_SSID, WIFI_PASSWORD, PI_HOST, OTA_PASSWORD
pio run -e cores3                                   # build
pio run -e cores3 -t upload                         # flash over USB (use the body's USB-C port)
pio device monitor -e cores3                        # serial log
pio test -e native                                  # host unit tests, no hardware needed
```

After the firmware joins Wi-Fi, open `http://<stackchan-ip>/` in a browser for the
head's device console (status, Follow people, a radar plot, head buttons). Wi-Fi
credentials remain in the gitignored `include/secrets.h` file.

OTA, after one USB flash with `OTA_PASSWORD` set:

```bash
STACKCHAN_OTA_HOST=<ip-from-screen> STACKCHAN_OTA_PASSWORD=<password> pio run -e cores3_ota -t upload
```

### 1b. Body display firmware (ESP32-P4X)

Requires PlatformIO Core 6.1.x (see `p4-body-firmware/CLAUDE.md`). The head is usually on USB at the same
time, so always name the port (`python3 tools/list_p4_ports.py` shows which is which).

```bash
cd p4-body-firmware
pio run -e esp32-p4x-evboard                                   # build (P4X v1.6, chip rev v3.x)
pio run -e esp32-p4x-evboard -t upload --upload-port <port>    # flash (esptool; the chip revision is checked first)
pio device monitor -e esp32-p4x-evboard --port <port>
pio test -e native                                             # BodyModel tests, no hardware needed
```

No Wi-Fi credentials go into the build. On first boot the body opens a setup access point
`StackChan-Body-XXXX` (the password is on its screen); join it and pick your network at
`http://192.168.4.1/`. Then set the Pi address in the device console at `http://stackchan-body-xxxx.local/`.
The full bring-up checklist is in [HARDWARE.md](HARDWARE.md#body-display-bring-up-checklist-slice-d).

### 2. Raspberry Pi backend

On the Pi (Raspberry Pi OS / Debian 12 or newer, Python ≥ 3.11; ours: a Pi 5 with Debian 13 and Python 3.13):

```bash
git clone <this repo> JFG3rd-AI-Companion        # or, from your dev machine: tools/deploy_pi.sh pi@<pi-host>
cd JFG3rd-AI-Companion
tools/pi_setup.sh --service                      # creates pi-companion/.venv and starts the companion at boot
                                                 # (prints the control-panel password once)
cd pi-companion && .venv/bin/pip install -e '.[voice]' && cd .. && tools/get_voices.sh   # the voices
# by hand instead of the service: cd pi-companion && .venv/bin/companion
```

Console commands:

```
status | devices | diag | latency
ping [head|body|all]   round-trip time (default: head)
look 0.3 -0.1          gaze target, -1..1           -> MANUAL_GAZE
head 15 8 0.4          yaw°, pitch°, speed 0..1     -> MANUAL_HEAD
auto                   back to AUTO_TRACK
selftest               slow servo test
emotion happy 0.8      emotion on every device (head and body); angry >= 0.85 adds a tantrum
gesture tantrum [I]    the head shakes, then looks up at the ceiling; the body huffs
body show Hello!       text card on the body display
body clear | status    remove the card | body details (screen, privacy, keys)
face … | body …        face and body looks (help lists them)
radar cal start 100    radar calibration: walk a line 1 m in front (then radar cal go|retry|save|cancel);
                       radar cal shows the values; radar cal set x|y|height (cm, ruler values)
say Hello! | voice     speak on the body | choose voices; volume 60
track on | off         the head follows the nearest person; track faces above|level|below
```

### Web pages

All local-network only; the full list with ports and logins is in
[UsersManual.md](UsersManual.md#web-pages-and-network-ports):
- **Control panel** `http://<pi-ip>:8080/` (password protected): drive and style the robot.
- **Body device console** `http://stackchan-body-xxxx.local/`: the body's status and settings.
- **Body Wi-Fi setup** `http://192.168.4.1/` on the body's own network during first setup.
- **Head device console** `http://<stackchan-ip>/`: status, Follow people, radar plot, head buttons.

### Control panel

With `companion` running, open `http://<pi-ip>:8080/` in a browser (any user name; the password is
`web.password` in `config/config.yaml`, or `COMPANION_WEB__PASSWORD`, or, when neither is set, printed in the
log at start). It drives emotions, the head, the body's cards and shows live state and the radar.

### 3. No hardware? Use the simulator

```bash
cd pi-companion && python3 -m venv .venv && .venv/bin/pip install -e '.[dev]'
.venv/bin/companion                                         # terminal 1
.venv/bin/python ../tools/fake_stackchan.py --scenario walk  # terminal 2: simulated head
.venv/bin/python ../tools/fake_body.py --touch-every 3       # terminal 3: simulated body display
```

Both simulators connect to the same server; `devices` in the console lists them.

## Development environment

- **VS Code** tasks (`Terminal → Run Task`): firmware build, upload, monitor, native tests, OTA and clean; Pi backend, simulator, tests, deploy and log tailing. Recommended extensions are in `.vscode/extensions.json`.
- **PlatformIO** is the only firmware build system. Dependencies are pinned in `platformio.ini`; there's no Arduino IDE project.
- **Python checks:** `cd pi-companion && .venv/bin/pytest && .venv/bin/ruff check src tests ../tools`.
- **Configuration:**
  - Firmware: `stackchan-firmware/include/Config.h` for pins, rates and limits, and `include/secrets.h` for credentials.
  - Body firmware: `p4-body-firmware/include/Config.h`; Wi-Fi and the Pi address are set on the device (setup portal, device console).
  - Pi: `pi-companion/config/config.yaml`, with overrides such as `COMPANION_STACKCHAN__LISTEN_PORT=9000`. The Claude model comes from `CLAUDE_MODEL`.

**macOS note:** `pio test -e native` uses the host C++ compiler. If it fails with "You have not agreed to the Xcode license agreements", either run `sudo xcodebuild -license accept` or use the Command Line Tools compiler for that command: `DEVELOPER_DIR=/Library/Developer/CommandLineTools pio test -e native`.

## Repository layout

```
stackchan-firmware/   PlatformIO project for the head (src/, include/Config.h, lib/<modules>, test/)
p4-body-firmware/     PlatformIO/ESP-IDF project for the body display (src/, components/, lib/BodyModel, web/)
pi-companion/         Python package `companion` (src/), config/, tests/
shared/protocol/      JSON Schemas + example messages (protocol contract)
shared/firmware/      C++ libraries shared by the head and body firmware (Protocol, Timing)
tools/                fake_stackchan.py, fake_body.py, firmware.sh, deploy_pi.sh, pi_setup.sh
docs/                 plan/ (master plan, M1 brief), diagrams/, wiring/, screenshots/
```

## Documentation

[ARCHITECTURE.md](ARCHITECTURE.md) · [HARDWARE.md](HARDWARE.md) ·
[PROTOCOL.md](PROTOCOL.md) · [ROADMAP.md](ROADMAP.md) · [CHANGELOG.md](CHANGELOG.md) ·
[UsersManual.md](UsersManual.md)

Planning documents: [complete project plan](docs/plan/StackChan_AI_Companion_COMPLETE_Project_Plan.md) · [Milestone 1 brief](docs/plan/StackChan_AI_Companion_Milestone1_Claude_Code_Prompt.md)

## Third-party components

- [StackChan-BSP](https://github.com/m5stack/StackChan-BSP) (MIT)
- [M5Unified](https://github.com/m5stack/M5Unified) and [M5GFX](https://github.com/m5stack/M5GFX) (MIT)
- [ArduinoJson](https://arduinojson.org) (MIT)
- [SpectraLab-P4](https://github.com/JFG3rd/SpectraLab-P4) (Apache-2.0, same author): body display components, copied with provenance (`p4-body-firmware/components/README.md`)
- [ESP-IDF](https://github.com/espressif/esp-idf), the ESP32-P4 board support package, esp_lvgl_port, esp_hosted, esp_wifi_remote, esp_websocket_client, mdns, button and led_strip (Apache-2.0); [LVGL](https://lvgl.io) (MIT)
- [arduinoWebSockets](https://github.com/Links2004/arduinoWebSockets) and [IRremoteESP8266](https://github.com/crankyoldgit/IRremoteESP8266) (LGPL-2.1; the latter is a StackChan-BSP dependency)
- [websockets](https://github.com/python-websockets/websockets) (BSD-3)
- [PyYAML](https://pyyaml.org) (MIT)

All are fetched by the package managers, not vendored.

## License

Licensed under the [Apache License, Version 2.0](LICENSE). See [NOTICE](NOTICE).

Third-party libraries keep their own licenses (listed above). All of them are compatible with
Apache-2.0 for this use: MIT and BSD are permissive, and the LGPL-2.1 libraries are fetched unmodified
by PlatformIO.
