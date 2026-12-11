# JFG3rd-AI-Companion

**A desktop robot that notices you, looks you in the eye, and talks with you, powered by Claude.**

A StackChan head with a living face, a 7" body display, a 24 GHz radar and two cameras, with a Raspberry Pi 5
doing the listening, speaking and thinking. English and German.

[![PlatformIO](https://img.shields.io/badge/PlatformIO-CoreS3%20%7C%20ESP32--P4-orange)](https://platformio.org/)
[![Python](https://img.shields.io/badge/Python-3.11%2B-3776AB)](https://www.python.org/)
[![Claude](https://img.shields.io/badge/Claude-Opus%20%7C%20Sonnet%20%7C%20Haiku%205.5-D97757)](https://www.anthropic.com/)
[![Languages](https://img.shields.io/badge/Speaks-EN%20%7C%20DE-green)](UsersManual.md)
[![Status](https://img.shields.io/badge/Status-M11%20everyday%20functions%20%C2%B7%20Pi%20swap%20next-blue)](ROADMAP.md)
[![License](https://img.shields.io/badge/License-Apache%202.0-blue)](LICENSE)

## Why this project exists

This project began as a personal engineering challenge while I was undergoing treatment for acute myeloid
leukemia (AML). During an extended hospital stay I wanted to keep learning, solving problems and building
something real: work I could pick up and put down around treatment, and that would still be there when I came
back to it. Engineering has always been one of the ways I make sense of complex problems, and this project became
a way to keep learning while facing a very different kind of challenge.

## What it does

- 👀 **Notices you.** A radar finds up to three people; the eyes turn first, then the head. The head camera then
  fine-tunes the aim to **eye contact**.
- 🙂 **Feels alive.** A procedural face with nine emotions, blinks, winks, glances and gestures. It gets drowsy
  when alone and falls asleep.
- 🎙️ **Listens.** Tap its head, press Talk, or say *"Hey Robot"*. On-device speech-to-text takes 0.2–0.8 s a
  sentence, and you can interrupt it mid-answer.
- 💬 **Talks with Claude.** It starts speaking while Claude is still writing, in natural local voices, with
  lip-sync, nods and captions. It knows who you are, where it is, and what you asked it to remember.
- 📷 **Sees.** *"What is this?"*, *"Scan this"* and *"What do you see?"* use two cameras. Pictures leave the house
  only when you ask.
- ⏰ **Helps every day.** Timers, alarms and **medication reminders**; weather, air quality and pollen; official
  storm warnings; a clock card. All of it answered locally, for free.
- 🔒 **Private by design.** A red key cuts the mic and both cameras. Speech becomes text on the Pi, and only the
  text you ask Claude about goes out.
- 💸 **Minds the budget.** It counts every cent, shows the credit left on its body, and steps down to Haiku at
  your limit.
- 🖥️ **Set up from a browser.** The Companion Control panel has every setting, a workspace for text, pictures and
  PDFs, a searchable archive and the logs. There is one HTTPS login for the robot and both devices.

## How it works

```
 LD2450 radar ──► body display (ESP32-P4X) ──UDP──► StackChan head (CoreS3)
                  speaker · mic · camera · keys       face · gaze · servos · camera
                         │                                   │
                         └──────── TLS WebSocket ────────────┘
                                        │
                              Raspberry Pi 5 companion
                  whisper.cpp · Piper · Claude + tools · faces · control panel
                                        │
                     Anthropic API · Open-Meteo · DWD warnings (HTTPS)
```

- **Reflexes stay local.** Following, blinking and idle life run on the head, even without the Pi.
- **The Pi orchestrates.** It handles speech in and out, memory, tools, cards for the body, and the control panel.
- **Claude decides what to say** and how it feels. It never sets servo angles.

Details: [ARCHITECTURE.md](ARCHITECTURE.md) · [PROTOCOL.md](PROTOCOL.md)

## Hardware

| Part | Role |
|---|---|
| M5Stack StackChan + CoreS3 | The head: face, 2 serial servos, camera, touch |
| ESP32-P4X-Function-EV-Board + 7" display | The body: screen, speaker, mic, 2 MP camera, keycaps |
| HLK-LD2450 24 GHz radar | Finds up to 3 people (mounted **upright**) |
| Raspberry Pi 5 | The companion (a Hailo-8L accelerator is next) |

Wiring, power and servo details: [HARDWARE.md](HARDWARE.md).

## Get started

- **Install and flash:** [SETUP.md](SETUP.md) covers the Pi, both firmwares, pairing, ports and the console.
- **No hardware?** Run the companion with simulated devices; see [SETUP.md → Simulator](SETUP.md#simulator-and-development).
- **Use it:** the [User Manual](UsersManual.md) covers what to say, what the buttons do and how to keep it private.

## Documentation

| Document | For |
|---|---|
| [UsersManual.md](UsersManual.md) | Living with the robot: plain-language guide |
| [SETUP.md](SETUP.md) | Installing, flashing, networking, console, troubleshooting |
| [HARDWARE.md](HARDWARE.md) | Parts, wiring, bring-up checklists |
| [ARCHITECTURE.md](ARCHITECTURE.md) | Tasks, timing and data flows |
| [PROTOCOL.md](PROTOCOL.md) | Messages between the devices and the Pi |
| [ROADMAP.md](ROADMAP.md) | Where it is and what is next |
| [CHANGELOG.md](CHANGELOG.md) | Every change, with measurements |

Planning: [complete project plan](docs/plan/StackChan_AI_Companion_COMPLETE_Project_Plan.md) ·
[Milestone 1 brief](docs/plan/StackChan_AI_Companion_Milestone1_Claude_Code_Prompt.md)

## Third-party components

[StackChan-BSP](https://github.com/m5stack/StackChan-BSP), [M5Unified](https://github.com/m5stack/M5Unified),
[M5GFX](https://github.com/m5stack/M5GFX), [ArduinoJson](https://arduinojson.org) and [LVGL](https://lvgl.io) (MIT) ·
[ESP-IDF](https://github.com/espressif/esp-idf), the ESP32-P4 BSP, esp_lvgl_port, esp_hosted, esp_wifi_remote,
esp_websocket_client, mdns, button and led_strip (Apache-2.0) ·
[SpectraLab-P4](https://github.com/JFG3rd/SpectraLab-P4) (Apache-2.0, same author; body components copied with
provenance) · [arduinoWebSockets](https://github.com/Links2004/arduinoWebSockets) and
[IRremoteESP8266](https://github.com/crankyoldgit/IRremoteESP8266) (LGPL-2.1, fetched unmodified) ·
[websockets](https://github.com/python-websockets/websockets) (BSD-3) · [PyYAML](https://pyyaml.org) (MIT).
All are fetched by the package managers, not vendored.

## License

[Apache License 2.0](LICENSE); see [NOTICE](NOTICE). Third-party libraries keep their own licenses, all
compatible with Apache-2.0 for this use.
