# Roadmap

Incremental milestones. Each one ends with working, tested software and a
hardware check. Items are not started until the previous milestone is stable
on real hardware.

## Milestone 1: Hardware foundation (software complete, hardware UNVERIFIED)

- [x] PlatformIO StackChan project builds (`cores3`, `native`, `cores3_ota`)
- [x] StackChan-BSP integration pinned; servo facts documented (HARDWARE.md)
- [x] LD2450 UART via `RadarSerial` (G18 RX / G17 TX, 256000 8N1)
- [x] Host-tested LD2450 parser (partial streams, garbage, corrupt and truncated frames, all 3 targets, signs)
- [x] Radar diagnostics (bytes, valid/invalid frames, resyncs, frame age, fps, targets)
- [x] Engineering status screen with a 3-target top-down plot
- [x] Wi-Fi + WebSocket client (own task, exponential backoff, heartbeat)
- [x] Protocol v1 + JSON Schemas, with firmware, Pi and simulator all conforming
- [x] `MotionOwner` (single motion path), `look` vs `head` semantics, non-blocking self-test
- [x] ArduinoOTA (`cores3_ota`)
- [x] Pi backend: WebSocket server, telemetry, CLI (`look`, `head`, `auto`, `selftest`, `diag`, `ping`, `status`)
- [x] Latency instrumentation (JSONL, p50/p95), link RTT live
- [x] Simulated StackChan for development without hardware
- [ ] **Hardware bring-up checklist** (HARDWARE.md) completed on the real unit

## Milestone 2: Tracking (no Claude)

- Target selection layer: nearest plausible human, position continuity, persistence, hooks for conversational target, gaze and speaking activity (later: camera identity)
- Target lock with hysteresis: `TARGET_ACQUIRED → FOLLOWING → TEMPORARILY_LOST → REACQUIRE → RELEASED`; no switching on single bad frames
- GazeController, natural model: eyes react at 0 ms, the head starts after 100–250 ms and catches up, the eyes recentre
- Dead zones, smoothing, velocity/acceleration limits, easing; no servo jitter on small radar noise
- `AUTO_TRACK` becomes radar-driven; `state.tracking` becomes meaningful
- `presence.provisional` becomes `false`

## Milestone 3: Procedural face

- FaceEngine (parametric eyes, pupils, lids, brows, mouth) replaces StatusView (the debug view moves to a touch-toggled overlay)
- BlinkEngine (normal, slow, double, asymmetric, sleepy; controlled randomness)
- Gaze on the face: micro-saccades, glances, thinking gaze, look-away and return
- ExpressionMixer with continuous emotion parameters and per-parameter transition times
- IdleBehaviour: subtle life, sleepy state, wake-up on approach
- Local demo mode cycling smoothly through expressions
- Protocol: `emotion` message

## Milestone 4: Raspberry Pi bridge (mostly done in M1)

- CLI grows `emotion <name|params>`, `gesture <name>`
- Pi-side telemetry views (status, latency)
- systemd service for headless operation

## Milestone 5: Speech

- Audio routing per config (Pi mic and speaker by default; StackChan options)
- VAD, streaming STT with partials, listening and speaking states
- TTS with sentence-level chunking and queued playback
- Lip-sync via the `mouth` amplitude/viseme stream; `speech` start/stop
- Latency marks for every pipeline stage

## Milestone 6: Claude

- Anthropic API streaming client; model from configuration (`CLAUDE_MODEL`)
- Personality from `config/personality.yaml`; conversational context
- Emotion/gesture metadata extraction that never delays speech (see ARCHITECTURE.md)

## Milestone 7: Streaming response

- Overlap STT → Claude → TTS → playback → face, guided by the latency logs
- Speak on the first natural phrase; interruption-safe queues

## Milestone 8: Personality

- Richer emotions, contextual gestures (GestureEngine offsets), conversational gaze
- Barge-in / interruption handling, idle personality
- Memory: conversation, summaries, persistent facts (vector search optional)

## Later (only after the core platform is stable)

StackChan camera · face detection and recognition · speaker and user identification ·
visual context and object recognition · multimodal Claude requests · MCP tools ·
calendar · weather · home automation and smart-home status · optional raw radar
telemetry mode.
