# Changelog

All notable changes to this project. Format: [Keep a Changelog](https://keepachangelog.com/en/1.1.0/).
Protocol changes are always listed explicitly.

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
