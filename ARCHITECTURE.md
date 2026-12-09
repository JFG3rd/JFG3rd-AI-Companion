# Architecture

## Principle

> **Claude provides cognition. The Raspberry Pi provides orchestration, speech
> and memory. StackChan (the head) and the ESP32-P4X body display provide
> embodiment. The LD2450 provides reflexive spatial awareness.**

- Claude never controls anything in real time.
- The Pi never runs the eye, servo or body animation loop. It sends meaning (an emotion, a card, a
  command); each device turns that into motion and pixels itself.
- The head and the body must each stay visually alive when Claude is thinking, the network stalls, the
  Pi is busy, the other device is off, or nobody is talking.
- Local inputs are reflexes: the body's keycaps (restart, privacy LED) work without the Pi.

## System overview

```
            ┌────────────────────────── Raspberry Pi 5 (Python, asyncio) ──────────────────────────┐
 body mic ─►│ audio/ (M4 B): VAD ─ STT(partial) ─┐            (mic and speaker are the body's,     │
  (/audio)  │                                    ▼             over the /audio WebSocket)          │
            │ conversation/ (M6-8): turn state, memory ── llm/ (M6): Claude streaming ──► emotion  │
            │                                  │                          │           extraction   │
 body  ◄─────│ audio/ (M4 A): Piper TTS (sentence chunks) ◄─────────────────┘ + mouth levels       │
 speaker    │                                                                                      │
            │                                                                                      │
            │ stackchan/ (M1, M1.2): DeviceServer · one session per role · protocol v1             │
            │ radar/ (M1): presence summary        services/ (M1): logging · latency JSONL         │
            └───────────▲──────────────────┬────────────────────────────▲────────────────────┬─────┘
       presence 5/1 Hz, │                  │ look / head / auto /       │ body_state 1 Hz,   │ emotion,
      state, diag 1 Hz, │                  │ selftest, track, emotion,  │ touch, button,     │ display_show,
                   acks │                  │ gesture, face_style,       │ privacy, acks      │ display_clear,
       (no role = head) │                  ▼ radar_cal, mouth           │ (role = body)      ▼ radar_view
┌───────────────────────┴──────────────────┴───────────┐   ┌────────────┴────────────────────┴───────────┐
│ StackChan head / CoreS3 (ESP32-S3, Arduino)          │   │ Body display / ESP32-P4X (ESP-IDF)          │
│  core 0: WebSocketBridge task (Wi-Fi, WS, OTA)       │   │  PiLink task (WS client, backoff)           │
│  core 1: App loop ─ RadarTracker ─ GazeController    │   │  App task: BodyModel ─ BodyView ─ cards     │
│          ─ MotionController ─ StatusView             │   │  LVGL: 7" 1024×600 DSI, GT911 touch         │
│  (M3: FaceEngine · ExpressionMixer · BlinkEngine     │   │  keycaps: Talk, Privacy (+ status LEDs)     │
│   · IdleBehaviour; M7: Gestures)                     │   │  Wi-Fi via on-board ESP32-C6 (SDIO)         │
│  BSP motion_task (50 Hz) ─► SCS0009 servos           │   │  device console (setup AP, settings)        │
└───────────────────────┬──────────────────────────────┘   └────────────┬────────────────────────────────┘
                        ▲ UART2 (PORT.C)                                ▲ UART1 (J1: GPIO4/5); every frame forwarded
                        │                                               │ to the head over UDP (RadarLink, not the Pi)
                 LD2450 radar, without a body display            LD2450 radar, with the body display
            (the radar is wired to one device; the head reads both sources and uses whichever delivers)
```

Both devices use the same WebSocket path and protocol; the `role` in `hello` tells them apart (see
[PROTOCOL.md](PROTOCOL.md)). Apart from the radar frames (RadarLink over UDP, body → head), they never
talk to each other directly: anything the body needs to know about the head, or the other way round, goes
through the Pi.

## Responsibilities

| Layer | Owns | Must not |
|---|---|---|
| **LD2450** | Raw positions of up to 3 people | — |
| **StackChan** | Radar decoding, target choice, gaze, head motion, face rendering, blinking, idle life, lip-sync playback, local reactions | Wait on the Pi for any reflex |
| **Body display** | Body animation (breathing, heartbeat, arms), rendering emotions, info cards, touch hit-testing, keycaps and their LEDs, the privacy switch | Wait on the Pi to animate or to show privacy |
| **Pi** | Speech I/O, conversation state, memory, Claude API, TTS, emotion/intent extraction, high-level commands, one session per device role | Stream servo angles, per-frame gaze or body poses |
| **Claude** | What to say, plus high-level intent (emotion, gesture name) | Produce servo angles or eye coordinates |

## Firmware structure (`stackchan-firmware/`)

| Module | Kind | Responsibility |
|---|---|---|
| `shared/firmware/LD2450` | pure C++ | Byte-stream frame parser, sign-magnitude decoding, stats; radar health, frame rate, provisional target choice. Shared with the body firmware |
| `shared/firmware/RadarLink` | pure C++ | The body → head UDP radar link: frame datagram, subscribe message, sequence tracking, subscription expiry |
| `lib/RadarTracker` | Arduino | Two sources at once: the PORT.C UART and RadarLink datagrams from the body display, each with its own parser; the one delivering frames is used (the UART wins). Publishes a `RadarSnapshot` |
| `shared/firmware/Protocol` | pure C++ | Protocol v1 encode/decode (ArduinoJson), with unknown-type tolerance. Shared with the body firmware (`lib_extra_dirs`) |
| `lib/RadarCalibration` | pure C++ | Sensor → body coordinates from the saved `radar_cal` (sign, aim, offset, height) |
| `lib/SpatialAttention` | pure C++ | M2: radar tracks (α-β filter, prediction, coasting through dropouts), ghost suppression, the nearest person with a switch margin, attention states |
| `lib/GazeController` | pure C++ | M2 natural model: the eyes go to the target at once, the head follows after a lag, the eyes recentre; the eyes cover what the head cannot reach |
| `lib/MotionController` | pure C++ | **Single writer of head targets.** `MotionOwner`, soft limits, dead zone, rate limit, self-test |
| `shared/firmware/Timing` | pure C++ | `RateLimiter` for independent loop rates (shared) |
| `lib/WebSocketBridge` | Arduino / FreeRTOS | Wi-Fi, WS client with backoff, ArduinoOTA, in its own task on core 0. Joins by scanning, then the saved networks in range in the preferred order; runs the Wi-Fi page's scans |
| `lib/WifiList`, `lib/WifiStore` | pure C++ / NVS | The saved networks (up to 8, preferred order, fixed address each) and the join order (host-tested); kept in NVS, seeded from `secrets.h`, edited on the shared Wi-Fi page |
| `lib/WebPortal` | Arduino | The head's device console (`/`, `/api/status`, `/api/track`, `/api/head`): status, follow people, radar plot, head buttons; callbacks into `App` |
| `lib/StatusView` | M5GFX | Engineering status screen; shown for 10 s on a screen tap, and during OTA |
| `lib/ExpressionMixer` | pure C++ | M3: emotion + intensity → `FaceParams`; eyes, pupils, brows and gaze on damped springs with anticipation, the rest eased; `IdleGaze`: glances, micro-saccades, look-aways, paced by the mood |
| `lib/BlinkEngine` | pure C++ | M3: irregular, double and sleepy blinks, per eye (one eye trailing, winks), the rate set by the mood |
| `lib/IdleBehaviour` | pure C++ | M3: awake → drowsy → asleep → waking from the time since the last interaction; face only |
| `lib/FaceEngine` | M5GFX | M3: draws `FaceParams` into any LovyanGFX target (the display, or an off-screen canvas for the Mac gallery) (anti-aliased eyes, pupils with highlight, lid cuts, squint, eyebrows, a nose, curved mouth) in a `FaceStyle` palette (set by `face_style`, kept in NVS) into a face-area sprite in internal RAM, pushed only when the frame changed (~33 ms per frame; ~39 ms with a shaped face or hair, whose background layer (face shape and hair, redrawn only on a style change) lives in a PSRAM sprite and is copied into each frame) |
| `lib/GestureEngine` | pure C++ | Keyframe gestures (`tantrum`), played by `MotionController::startGesture()` as the `Gesture` owner with wider pitch limits; returns to the start pose, and a command mid-gesture returns there first |
| `src/HardwareInit` | app | StackChan-BSP bring-up and motion safety configuration |
| `src/StackChanHeadActuator` | app | `IHeadActuator` over BSP `Motion`: the only code that touches the servos |
| `src/ScreenTask` | app / FreeRTOS | The only code that draws: face, status and OTA screens in their own task on core 0; the loop publishes the newest frame |
| `src/App` | app | Wires the modules together, routes messages, runs the rate-limited loop |
| `lib/LipSync` | placeholder | README only (M5) |

The pure modules build for the host (`pio test -e native`), so parsing, protocol
and motion logic are tested without hardware.

### Threads and timing on the ESP32

| Context | Core | What runs | Why |
|---|---|---|---|
| Arduino `loop()` | 1 | Radar drain/process, attention, gaze, motion ticks, telemetry, face logic, the web portal | Cooperative and non-blocking. Every activity has its own rate limiter; slowest pass ~5-10 ms |
| `screen` task | 0 | Drawing the face (30-40 ms a frame) and the status screen | Drawing used to stall the loop; the loop now only publishes the newest frame |
| `net` task | 0 | Wi-Fi, WebSocket client, ArduinoOTA | TCP connect, DNS, or OTA can block for seconds inside the libraries. Isolating them keeps the reflex loop alive |
| BSP `motion_task` | any | Spring animation of both servos at 50 Hz | Provided by StackChan-BSP; we only set targets |

- The loop and the net task communicate through FreeRTOS **ring buffers** (TX/RX messages) and a mutex-protected status snapshot. Neither side ever waits on the other.
- The UART driver buffers radar bytes in the background (2 KB), so a slow display push (~30 ms) never loses radar data.

Loop rates (all in `include/Config.h`, all independent):

| Activity | Default |
|---|---|
| `RADAR_READ_RATE_HZ` | 0 = every loop pass (drain whenever bytes are available) |
| `RADAR_PROCESS_RATE_HZ` | 20 Hz |
| `GAZE_UPDATE_RATE_HZ` | 30 Hz |
| `HEAD_UPDATE_RATE_HZ` | 25 Hz max servo target writes (the BSP interpolates at 50 Hz) |
| `DISPLAY_UPDATE_RATE_HZ` | 5 Hz |
| `PRESENCE_TELEMETRY_OCCUPIED/EMPTY_RATE_HZ` | 5 / 1 Hz |
| `WEBSOCKET_TELEMETRY_RATE_HZ` | 1 Hz (`state` + `diag`) |

### Head ownership (`MotionOwner`)

Exactly one subsystem owns the **base head pose** at a time.
`MotionController::submit(source, pose, speed)` ignores requests from anyone
but the owner.

| Owner | Entered by | Source of base pose |
|---|---|---|
| `AUTO_TRACK` (default) | boot, `auto`, `track` on, or 60 s after the last `look`/`head` while following (`MANUAL_RELEASE_MS`) | M1: holds the current pose. M2: radar target via GazeController |
| `MANUAL_GAZE` | `look x y` | GazeController mapping of the look target |
| `MANUAL_HEAD` | `head yaw pitch` | The explicit pose |
| `CALIBRATION` | `selftest` | Self-test sequence; restores the previous owner at the end |
| `GESTURE` | reserved | Gestures normally apply **offsets** on top of the owner's pose rather than taking ownership |

Changing owner drops the previous owner's pending target (the head brakes to a stop where it is) and
cancels a running self-test. OTA suspends all servo writes.

**Smooth moves (2026-12-06).** The BSP drives each servo with a critically damped spring, whose acceleration is
highest at the very first instant: every new goal started with a jolt. `MotionController` now plans the path
itself (`HeadTrajectory`: per axis, limited speed, acceleration 400°/s² and jerk 3000°/s³, braking that allows
for the jerk limit, no overshoot) and sends a pose every 20 ms at the BSP's stiffest spring, which then just
follows. After the head was limp the path starts from the servos' measured angles. The gaze takes the head's
place on that path for the eyes (`GazeController::trackHead`), and moves the head only beyond the eyes' share
(10° yaw, 7° pitch) after 350 ms.

### `look` vs `head`

- `look` is **attention**: a normalized direction the robot should attend to. The StackChan decides how the eyes and head achieve it.
  - M2 implements the natural sequence: eyes jump first (0 ms), the head starts after 100–250 ms and catches up, then the eyes drift back to centre. Dead zones, smoothing, velocity/acceleration limits and hysteresis apply.
- `head` is an **explicit physical pose** for diagnostics, calibration and overrides. It bypasses gaze logic.

## Body display firmware (`p4-body-firmware/`, Milestone 1.2)

The ESP32-P4X body display is a second device on the same WebSocket path, with `role: "body"` in its
`hello`. It follows the head's rule: **it never waits on the Pi**. With no Pi, no Wi-Fi or even no
display it keeps breathing, its heart keeps beating, and the keycaps and their LEDs keep working.
ESP-IDF 5.5.6 (not Arduino); the hardware plumbing is copied from SpectraLab-P4
(`p4-body-firmware/components/README.md`).

| Module | Kind | Responsibility |
|---|---|---|
| `lib/BodyModel` | pure C++ | `BodyModel`: emotion + intensity → pose (arm angles, heart rate and colour, breathing, glow) with easing; `BodyLayout`: geometry and touch hit-testing for landscape and portrait; `CardModel`: card lifetime; `StatusLeds`: keycap colours. Native-tested |
| `shared/firmware/Protocol`, `Timing` | pure C++ | Same library as the head |
| `src/PiLink` | FreeRTOS | `esp_websocket_client` in its own task: ring buffers, backoff, keepalive, RSSI polling |
| `src/AudioLink` | FreeRTOS | Second WebSocket (`/audio`, binary): speech into a PSRAM jitter buffer, played by its own task through `components/audio_io` (ES8311); volume saved in NVS |
| `src/RadarBridge` | FreeRTOS | Optional LD2450 on UART1 (J1 GPIO4/5): checks frames with the shared parser and forwards them to the subscribed head over UDP; keeps the latest frame for the plots; finds the radar's baud rate by itself (firmware 2.14 came up at 9600) |
| `src/App` | app | The non-blocking tick: link, messages, keys, touches, model, render, telemetry |
| `src/MenuView`, `OtaView`, `RadarPlot` | LVGL | The full-screen menu (status, radar plot, volume and brightness, mute, privacy, calibration; closes after 60 s), the update screen during an upload over Wi-Fi, the live radar plot (in the menu and beside a `radar` card) |
| `src/BodyView`, `CardView`, `StatusOverlay` | LVGL | The figure: a blue shirt tapering to a waist and navy pants flaring to the hips (filled polygons with bold outlines, drawn by LVGL triangles and polylines), sleeves, legs, belt, red sneakers, light-grey robot hands and neck, the heart; the text card (beside the body or full screen); bottom status bar and setup panel |
| `components/net_mgr` | from SpectraLab | Wi-Fi via the C6 (ESP-Hosted), the saved networks in a preferred order (scan at start-up, the ones in range first), setup AP + captive DNS, mDNS, SNTP |
| `components/display_hw` | from SpectraLab | EK79007 DSI panel, GT911 multi-touch, LVGL port, rotation |
| `components/panel_button` | from SpectraLab | Keycaps: debounced switches, SK6805 LEDs, 2 s hold = restart |
| `components/web_server`, `settings_mgr` | from SpectraLab | Device console (Wi-Fi setup, Pi address, rotation, brightness, status, firmware update with progress callbacks, log); settings in NVS |

| Context | Core | What runs | Why |
|---|---|---|---|
| `app` task, prio 3 | 1 | `App::tick` every 5 ms: render at 30 Hz, `body_state` 1 Hz, ping 0.5 Hz | Takes the LVGL lock with a 10 ms timeout: a busy UI costs a frame, never a stall |
| `pi_link` task, prio 3 | 0 | Connect/backoff, TX drain, RSSI | Socket and C6 RPC calls may block; the app never makes them |
| `radar` task, prio 5 | 0 | UART read (20 ms timeout) → parser → UDP to the head; subscribe handling | Above the app, so a frame leaves within ~20 ms |
| `esp_websocket_client` task | any | RX frames → reassembly → RX ring | Library-owned |
| LVGL port task, prio 4 | any | Drawing, touch read; touch events → app queue | Above the app so rendering is never starved |
| button timer task | any | Keycap events → app queue; the restart hold | Must never block |
| httpd task | any | Device console | Reads a snapshot, posts setting changes |

**Screen layout.** The body never moves, because the StackChan head is mounted on it: the neck touches
the top edge, and in landscape the figure is as far left as a horizontal arm allows, with info cards to
its right (portrait: cards underneath). A text too long for that card is shown full screen, and the
body is hidden until the card is cleared or expires. The status bar runs along the bottom.

Touches are hit-tested in the app task against the layout and the current pose (heart, torso, the arms
where they are drawn right now, card) and sent as `touch` events, at most 5 per second. The privacy state belongs to the body: Key 2 toggles it locally (red LED at once), stores
it in NVS so a restart cannot quietly switch it off, and reports it; later the Pi enforces it by
stopping audio and camera.

## Pi structure (`pi-companion/src/companion/`)

| Module | Milestone | Responsibility |
|---|---|---|
| `assistant.py` | M1 | Entry point: config, logging, server, CLI, signal handling |
| `config.py` | M1 | `config/config.yaml` + `COMPANION_<SECTION>__<KEY>` env overrides; `CLAUDE_MODEL` |
| `stackchan/protocol.py` | M1, M1.2 | Envelope encoder (1023-byte limit), decoding, version negotiation, roles, field helpers for `look`/`head`/`emotion`/`display_show` |
| `stackchan/websocket.py` | M1.2 | `DeviceServer`: one path for every device, role from `hello`, one session per role, broadcast, per-device ping RTT |
| `stackchan/session.py` | M1.2 | One connected device: socket, sequence numbers, request/ack correlation |
| `stackchan/state.py` | M1, M1.2 | Per-role state: head (radar, state, diag) and body (screen, card, touches, keys, privacy) |
| `radar/target_state.py` | M1 | Latest presence with staleness |
| `radar/calibration.py`, `radar/cal_routine.py` | M2 | Radar mounting calibration by walking a line: follows the walking person (still ghosts ignored), fits a line per walk (RANSAC, then least squares), finds the sign and the aim; offsets and height are typed in. The guided routine: spoken prompts, a live view on the body (`radar_view`) and in the panel |
| `looks_memory.py` | M1.2 | Face width/height and body size remembered per body figure (`state/looks.json`) |
| `web/` | M1.3 | The control panel: HTTP + WebSocket, Basic auth, runs console lines |
| `services/latency.py` | M1 | Named marks → durations → JSONL + p50/p95 |
| `services/logging.py` | M1 | Console + rotating file logs |
| `cli.py` | M1 | Development console |
| `sim/fake_stackchan.py`, `sim/fake_body.py` | M1, M1.2 | Protocol-faithful simulators of the head and the body display (shared base `sim/fake_device.py`) |
| `audio/frames.py`, `audio/hub.py` | M4 | The body's `/audio` link: binary framing; one body connection, paced playback, stop, volume, capture on/off |
| `audio/tts.py` | M4 | Piper sentence by sentence in a worker thread, resampled to 16 kHz; pitch by resampling with the pace kept |
| `audio/voices.py` | M4 | The voice catalogue (en, de), the choice per language (`state/voice.json`), downloads |
| `audio/stt.py`, `audio/listening.py` | M4 | The endpointer and Whisper (en/de; short words padded): whisper.cpp with the encoder's window cut to the sentence (default where installed), faster-whisper as the fallback (hotwords while a card waits); the listening modes (tap, wake phrase, always), privacy, replies |
| `audio/wake*.py`, `audio/commands.py`, `audio/replies.py` | M4 | Wake phrases (openWakeWord, typed phrases spotted by Whisper, training on the Pi); voice commands; simple answers |
| `captions.py`, `status_bar.py` | M4, M6 | Captions under the body; what the Pi puts on the body's status bar (the Claude cost, the time zone) |
| `llm/claude.py` | M6 | Claude: async streaming client, the key from `secret_store.py`, a tool loop (weather, web search), costs per response, budgets (Haiku at the limit), note clean-up |
| `llm/weather.py`, `llm/costs.py` | M6 | The `get_weather` tool (Open-Meteo forecast plus air quality and pollen, kept 60 min, 5–360; also the spoken summary the robot gives without Claude); list prices, credit and budgets (`state/costs.json`) |
| `weather_alerts.py`, `cards/warning.py` | M11 | Official DWD weather warnings through Bright Sky (Germany only), checked every 10 min, from a chosen level; the red warning card (`state/alerts.json`) |
| `schedule.py`, `when.py`, `llm/robot_tools.py`, `cards/rows.py`, `audio/chime.py` | M11 | Timers, alarms and reminders (`state/schedule.json`): times and durations as said in English and German, ringing with a chime, the words and a card until "done", Claude's reminder tools, the generic title-and-rows card |
| `announce.py` | M11 | Speaks unasked only when it's allowed: not during quiet hours (default 22:00–07:00), not while busy, with someone near (`state/announce.json`) |
| `profile.py`, `secret_store.py` | M6 | Who it lives with, places by network, notes (`state/profile.json`); write-only secrets (mode 600) |
| `cards/` | M6 | Cards the Pi draws with Pillow (weather, clock) at the body's card size, served as RGB565 at `/card/<token>` on the device port |
| `conversation/` | M6–8 | Turn manager, state, memory (later: the archive, T4) |

Everything on the Pi runs on one asyncio loop. Blocking work (stdin, speech-to-text, Piper, drawing cards,
HTTP lookups) moves to threads or executors, never onto the event loop. Only the Pi talks to the internet:
the Anthropic API (Claude, web search) and Open-Meteo (weather). In the Claude reply mode the text of what it
heard (never the sound), the profile and the notes go to Anthropic; nothing leaves the Pi otherwise.

## Data flows

1. **Reflex loop (on the StackChan).** LD2450 → UART → `LD2450Parser` → `RadarTracker` → (M2: target selection) → `GazeController` → `MotionController` → BSP motion task → servos. With the body display the radar is wired to the P4X, which forwards each raw frame over one UDP hop straight to the head (no Pi, measured 0 loss); everything from `LD2450Parser` on is unchanged and runs on the head.
2. **Awareness (StackChan → Pi).** A `RadarSnapshot` is summarized into `presence` at 5 / 1 Hz, with `state` and `diag` at 1 Hz. The Pi keeps a `TargetState` for high-level decisions such as "someone arrived" or "who am I talking to".
3. **Intent (Pi → StackChan).** Commands (`look`, `head`, `auto`, `selftest`, `track`, `emotion`, `gesture`, `face_style`, `radar_cal`, `mouth`; later `speech`) carry a `request_id` when the Pi needs an `ack`.
4. **Eye contact (head camera → Pi → head, M9 slice 2, 2026-12-06).** The head stamps each live frame
   (`X-Head`: its pose and clock); the Pi (`vision/faces.py`) finds the face (`FaceDetector`: OpenCV YuNet on the
   CPU, ~7 ms a 320×240 frame on the Pi 5; the Hailo-8L after the Pi swap) and sends `face` with the stamp; the
   head (`lib/EyeContact`) turns it into a small correction of the radar direction. Runs only while useful and
   allowed (eye contact on, privacy off, someone near, following); finding faces on the head did not fit (the
   framework's ESP-DL lacks the model's layers; it cost ~10 KB of internal RAM).
5. **Conversation (Pi, M4–7), fully overlapped:**
   ```
   VAD start ──► attentive face (local, immediate)
   speech ─► partial STT ─► end of speech ─► Claude stream ─► first sentence ─► TTS ─► playback
                                              └─► emotion/gesture metadata (async) ─► StackChan
   ```

## Latency budget (targets to measure against, from M4)

| Stage | Target | Instrumented as |
|---|---|---|
| Voice detected → StackChan attentive face | < 100 ms (local) | `voice_detected` → `stackchan_first_movement` |
| End of speech → STT final | < 250 ms (2026-12-07: 0.2–0.8 s with whisper.cpp base, after the 0.8 s pause; was ~3 s) | `end_of_speech` → `stt_complete` |
| Claude request → first token (TTFT) | < 500 ms | `claude_request_start` → `claude_first_token` |
| First phrase → first audio | < 250 ms | `tts_first_request` → `tts_first_audio` |
| **End of speech → first audio played** | **< 1.0 s target, < 0.7 s stretch; 1.5 s is the hard ceiling** | `end_of_speech` → `playback_first_audio` |
| Pi ↔ StackChan RTT | < 30 ms on LAN | `stackchan_rtt` (M1, live) |

How the sub-second target is reached:
- **End-of-speech detection is the biggest hidden cost.** A fixed 700 ms silence
  timeout would use most of the budget by itself. Use streaming STT with a short,
  adaptive endpoint (roughly 300 ms), and start Claude on a stable partial
  transcript where it is safe to do so.
- **TTFT:** use a fast Claude model for the spoken reply (model from `CLAUDE_MODEL`),
  prompt caching for the fixed system/personality prompt, and a small, selectively
  retrieved context.
- **Speak early:** send the first short phrase (not the first full sentence) to a
  streaming TTS and start playback on the first audio chunk.
- **Hide what remains:** the face reacts locally within 100 ms (listening, then
  "thinking" gaze), so the robot never looks frozen while it waits.

The event names are already defined in `services/latency.py`. M1 records the
StackChan connection and link RTT. The rule is to measure first and optimize
second.

## Structured LLM output without delaying speech (plan for M6)

Claude never emits servo angles. The plan is to **stream plain text for speech
immediately** and carry behaviour metadata separately:

- **Preferred: inline control tags** at sentence boundaries, for example `⟨emo v=0.6 a=0.4 cur=0.7⟩` or `⟨gesture curious_tilt⟩`.
  - A streaming `emotion_parser` strips the tags before TTS and forwards them as `emotion` / `gesture` messages.
  - Speech starts on the first complete sentence; metadata updates arrive asynchronously.
- **Alternative:** a fast parallel classification of the reply or user turn (smaller model) that updates emotion while the main reply streams.
- **Rejected:** requiring a complete JSON object before speaking. It delays TTS until generation ends.

The final choice will be made in M6 after measuring TTFT with each approach.

## Web interfaces

There are two web interfaces with different jobs (the body display has a smaller console of its own,
`http://stackchan-body-xxxx.local/`: status, Wi-Fi setup portal, Pi address, rotation, brightness, firmware
update, log). Every
page and port is listed in [UsersManual.md](UsersManual.md#web-pages-and-network-ports). Neither depends on the internet: no cloud, no CDNs,
and no external fonts or scripts. Both are reachable only on the local network and require a password.

### Trust, logins and HTTPS (M1.4, 2026-12-05)

- **The robot CA** (`pi-companion/src/companion/web/certs.py`, `state/ca/`): an EC P-256 CA on the Pi, with
  name constraints (private IPv4 and `.local` only; not critical, because mbedtls on the devices refuses
  critical extensions it does not know). It signs the Pi's certificate (`pi-companion.local`, its host name and
  addresses; renewed at start) and one per paired device. Users install the CA once per browser device
  (`http://<pi>:8080/ca`).
- **Pairing** (`pairing.py`, `shared/firmware/DeviceCert`): each device makes its own key (NVS; never sent). An
  unpaired device connects to the plain port and sends a signing request in `hello`; the Pi replies `hello_ack
  {accepted:false, error:"pairing", ca}`, both show a code derived from the device's public key and the CA, and
  *Accept* on the panel sends the certificate (`cert`). Everything in the exchange is public; the code catches a
  machine in between. The device pins that CA (trust on first use).
- **The device link**: paired devices use `wss://` on the TLS port (plain port + 1) with their certificate as the
  client certificate and check the Pi's (`pi-companion.local`, from the pinned CA). Only those sessions are
  *trusted* and get secrets (`camera_key`, `auth_config`); the devices refuse secrets over the plain link. The
  plain port serves pairing, the simulators on the Pi, and (with `allow_plain`) older firmware.
- **One login, three sites** (`web/auth.py`, `shared/firmware/WebAuth`): the Pi owns the password (PBKDF2-SHA256
  hash) and a signing key with a generation; paired devices get them (`auth_config`) and check passwords and
  tokens themselves. Session cookie `s1.<gen>.<expiry>.<nonce>.<mac>`, one-time tickets
  `t1.<gen>.<expiry>.<nonce>.<host>.<mac>` (HMAC-SHA256, 16 bytes). Browsers keep a cookie jar per address and
  Safari blocks third-party cookies, so the login moves between sites by top-level navigation only: links go
  through `/sso/go` (a ticket to the peer's `/sso/accept`), and a login page first visits each peer's
  `/sso/check`, which sends the browser back with a ticket if it is logged in there. Tickets only go to the
  addresses in the peer list. *Log out everywhere* moves to a new key and generation.
- **Servers**: the panel (`websockets`, GET only: the password goes over an `/auth` WebSocket and comes back as a
  ticket); the body (`esp_https_server`, every route behind `webauth_httpd`'s `wa_guard`); the head (the same, its
  handlers handed to the main loop through a queue so they still run there). Port 80/8080 redirects to HTTPS
  (the body's setup access point excepted). The OTA password is the devices' maintenance login.

### StackChan device console (standalone)

**Now (2026-10-03):** the first part is on the head (`lib/WebPortal`; since M1.4 `esp_https_server`, the
handlers still run in the main loop): status,
follow people and the face height, a live radar plot, the calibration in use, head buttons and links to the
body's page and the control panel. The rest below is the target.

The StackChan has its own full debug and settings website. It works with **no Pi, no router and no
internet**: if Wi-Fi fails, it starts its own access point with a captive setup page.

| Page | Content |
|---|---|
| Dashboard | Wi-Fi, IP, RSSI, Pi link and RTT, uptime, free heap/PSRAM, firmware version, motion owner |
| Radar | Live top-down plot of all 3 targets, frame rate, valid/invalid frames, resyncs, active target |
| Logs | Live log stream with level and module filters, pause/search, download as a text file |
| Diagnostics | Loop and task timing, core load, WebSocket counters, servo state, protocol message counts |
| Settings | Wi-Fi, Pi host/port, radar X sign, brightness, telemetry rates; export/import as JSON; factory reset |
| Calibration | Head neutral pose and soft limits with live jog buttons; later: face/eye tuning parameters |
| Firmware | Firmware upload (OTA) and reboot |

Design rules:
- **Never slows the real-time path.** The HTTP server runs in the core-0 network task at low priority, with a
  small connection limit (2–3 clients). Live views are rate-limited snapshots, the same `state`/`diag`/`presence`
  data the Pi receives, encoded by the same `Protocol` library, so no logic is duplicated.
- **Self-contained assets:** HTML, CSS and JS are gzipped and stored in flash (LittleFS partition), so the
  pages load with no outside connection.
- **Logs:** a ring buffer in PSRAM (for example 256 KB), fed by the ESP-IDF log hook and served live over a
  WebSocket. Optional persistence to the microSD card is written in **batched, rate-limited bursts**, because the
  SD card shares the SPI bus with the display (G35–G37) and must not cause dropped face frames.
- **Settings in NVS:** every value is validated and clamped by the firmware (the same limits as `Config.h`).
  Safe values apply live; others take effect on reboot. `Config.h` provides the defaults, and NVS overrides them.
  This also removes the need to compile Wi-Fi credentials into the firmware.
- **Server:** ESP-IDF's built-in `esp_http_server` (it has its own task and supports WebSockets), so no extra
  web framework is needed.

### Pi companion website

**Now: the control panel** (`pi-companion/src/companion/web/`, `http://<pi>:8080/`). A page for trying and
debugging the robot: emotions with intensity, head sliders and a gaze pad (behind a "head control enabled"
switch), auto/self-test/diagnostics, body cards and orientation, live state of both devices, a radar plot and a
free console. Orientation is a body setting that applies at boot, so `body rotate` stores it through the body's
own settings API (the address its WebSocket came from) and restarts it, rather than adding a protocol message.
It sends the terminal console's command lines over one WebSocket, so both share one parser and one
`CommandRunner`; the server pushes the device state twice a second. It is built on the `websockets` library
already used for the devices (no web framework), behind the robot login over HTTPS (above), and LAN only. Moving the arms on their own waits for the `gesture` message.

**Later**, the same site grows into everything that needs storage and history:
- conversation transcripts and camera images, with download, delete and automatic retention limits;
- personality, voice and audio routing settings (the Claude model, key, profile and costs are there since
  2026-12-02);
- service logs and latency dashboards (from the JSONL traces);
- later, a memory browser.

Conversations and images are stored on the Pi, not on the StackChan's SD card, because of the shared SPI bus
and because memory belongs to the Pi layer. The Pi site links to the device console for device-level details.

**Privacy:** everything stays on the local network, behind a password. A visible face cue shows whenever the
camera captures an image.

## Audio routing

**Chosen in M4 (user, 2026-10-03): the body's microphone and the body's speaker; speech-to-text and the
Piper voices run on the Pi.** Audio travels on its own WebSocket per body (`/audio`, binary 20 ms frames
of 16 kHz PCM; PROTOCOL.md). On the body, `src/AudioLink` runs the socket (core 0) and a playback task
(core 1, priority 6) that drains a 4 s PSRAM jitter buffer into the ES8311 (`components/audio_io`, one
full-duplex I2S controller; the NS4150B amp on only while sound plays). On the Pi, `audio/hub.py` paces
speech to real time plus a 1.5 s lead and `audio/tts.py` synthesizes sentence by sentence in a worker
thread, resampled from 22.05 to 16 kHz.

**Speech-to-text (2026-12-07):** an energy endpointer ends a sentence 0.8 s after the voice stops; then
**whisper.cpp** (pywhispercpp, built on the Pi for the Cortex-A76, 8-bit `ggml-<size>-q8_0` models in
`state/stt/cpp/`) decides English or German (only those two count) and transcribes with the encoder's window
(`audio_ctx`) cut to the sentence plus 2 s, in steps of 32 positions (50 a second; Whisper's own window is
1500 = 30 s, which made faster-whisper take ~3 s for any sentence). Timestamps stay on (without them, in the short window,
short sentences repeated), loops of a phrase are cut to one, and labels such as `[BLANK_AUDIO]` are dropped. On the
Pi 5, base: 0.2–0.8 s a sentence. `WhisperStt` picks the engine per model: whisper.cpp where it and the model
are installed, else faster-whisper (`listen engine`, kept in `state/stt/choice.json`).

Earlier options, still in the config: `audio.input` / `audio.output`: `pi` | `stackchan`. See HARDWARE.md for the three options. Lip-sync always uses a
mouth amplitude or viseme stream to the StackChan, or local playback analysis when audio plays on the StackChan.

## Physical interconnects

All external peripherals attach to the CoreS3's HY2.0-4P ports (PORT.A I²C, PORT.B GPIO,
PORT.C UART) with **Seeed Studio Grove cables**. The connectors are mechanically compatible, the
cables latch (important on a moving head), and the colour convention is the same everywhere
(black GND, red 5 V, yellow/white signals).

| Link | Port | Cable |
|---|---|---|
| LD2450 radar (fixed base) → body display (with the P4X) | J1 header: 5V, GND, GPIO4/5 | the radar's supplied Dupont cable, directly |
| LD2450 radar (fixed base) → StackChan head (without the P4X) | PORT.C, UART G17/G18 | [Grove - 4 pin Male Jumper to Grove 4 pin Conversion Cable](https://www.seeedstudio.com/Grove-4-pin-Male-Jumper-to-Grove-4-pin-Conversion-Cable-5-PCs-per-Pack.html) into the radar's supplied Dupont cable |
| Future Grove sensors | PORT.A / PORT.B | [Grove Universal 4 Pin Buckled Cable](https://www.seeedstudio.com/Grove-Universal-4-Pin-Buckled-20cm-Cable-5-PCs-pack.html) (20 / 30 / 50 cm) |
| StackChan ↔ Raspberry Pi 5 | none (Wi-Fi) | no cable; WebSocket over the LAN |
| Body display (ESP32-P4X) ↔ Raspberry Pi 5 | none (Wi-Fi via the on-board C6) | no cable; the same WebSocket path, `role: "body"`. Power: its own 5 V USB, plus one for the LCD |
| Keycaps → body display | J1 header, 3V3 only | Grove to jumper; pins in [HARDWARE.md](HARDWARE.md#keycaps-seeed-grove-mech-keycap--2) |

Exact pin mapping, cable routing across the servo joints and the radar's non-standard wire colours
are in [HARDWARE.md](HARDWARE.md#ld2450-connection-two-options).

## Extensibility (later, not now)

These hooks are left open:
- **Cameras and face recognition** (M9): the body's 2 MP camera (fixed, wide view; the picture source for
  Claude, faces found on the P4) and the head's camera (moves with the head; the fine aim for eye contact),
  both a target-identity input to the M2 target-selection layer.
- **Speaker ID:** feeds conversational target lock.
- **Multimodal Claude:** under `llm/`.
- **MCP tools, calendar, weather, home automation:** Pi-side services.

None of them change the reflex path.
