# StackChan AI Companion --- Repository Bootstrap + Milestone 1

## Project Context

Create a new project from scratch at:

`~/stackchan-ai-companion`

The project is a personal AI desktop companion based on:

-   M5Stack StackChan / CoreS3
-   Official M5Stack StackChan body
-   Two SCS0009 TTL serial-bus feedback servos
-   Raspberry Pi 5
-   HLK-LD2450 24 GHz mmWave human-tracking radar
-   Anthropic Claude API in later milestones
-   VS Code as the primary IDE
-   PlatformIO as the authoritative ESP32 firmware development/build
    environment
-   Python on Raspberry Pi 5
-   Git for source control

This pass implements **Milestone 1 only**.

Milestone 1 proves:

-   StackChan/CoreS3 firmware builds
-   StackChan display works
-   servo interface can be initialized and safely controlled
-   LD2450 UART communication works
-   LD2450 frames can be decoded reliably
-   Wi-Fi works
-   persistent WebSocket communication between Raspberry Pi and
    StackChan works
-   Pi → StackChan commands work
-   StackChan → Pi telemetry works
-   host/native tests work
-   the project structure is ready for later milestones

Do **not** implement Claude integration, STT, TTS, procedural facial
animation, emotional behavior, camera processing, gestures, long-term
memory, or other later functionality yet.

The goal is to create a clean, reproducible foundation rather than
attempting the complete robot in one pass.

------------------------------------------------------------------------

# Development Philosophy

## Claude

Claude provides cognition.

Later responsibilities:

-   language generation
-   reasoning
-   conversational context
-   high-level emotional intent
-   high-level gesture intent
-   tool use

Claude must never directly generate servo angles, radar filtering, raw
eye coordinates, or real-time motion loops.

## Raspberry Pi 5

The Pi provides orchestration.

Later responsibilities:

-   speech recognition
-   TTS
-   conversation state
-   Claude API access
-   memory
-   audio pipeline
-   high-level behavioral state
-   StackChan communication

## StackChan / CoreS3

StackChan provides embodiment.

Responsibilities include:

-   radar input
-   local human tracking
-   head control
-   future procedural face
-   future eye movement
-   future blinking
-   future gestures
-   future lip-sync
-   immediate reactions
-   local idle behavior

## LD2450

The LD2450 provides fast spatial awareness.

The local real-time path should eventually be:

`LD2450 → CoreS3 → gaze/head`

It must not require:

`LD2450 → Pi → network → CoreS3`

for every physical movement.

StackChan should eventually remain visually alive even when Claude is
thinking, the network is temporarily slow, the Pi is busy, or there is
no active conversation.

------------------------------------------------------------------------

# Milestone 1 Scope

Implement only:

1.  Repository structure
2.  PlatformIO project
3.  StackChan/CoreS3 initialization
4.  Servo initialization
5.  LD2450 UART input
6.  LD2450 parser
7.  Radar diagnostics
8.  Temporary engineering/status screen
9.  Wi-Fi
10. WebSocket connection
11. Protocol v1
12. Raspberry Pi Python service
13. Raspberry Pi CLI
14. Simulator/fake StackChan
15. Native parser/protocol tests
16. Pi-side tests
17. Documentation
18. Hardware bring-up checklist

Do not implement later-stage intelligence or personality.

------------------------------------------------------------------------

# Authoritative Development Environment

## VS Code

VS Code is the primary IDE for the complete project.

Create useful configuration under `.vscode/`, including where
appropriate:

-   `tasks.json`
-   `settings.json`
-   `extensions.json`

Useful tasks should include:

-   build StackChan firmware
-   upload firmware
-   serial monitor
-   clean firmware
-   run native tests
-   run Raspberry Pi tests
-   launch Raspberry Pi backend
-   launch fake StackChan
-   OTA upload later

Do not add unnecessary IDE-specific complexity.

## PlatformIO --- Authoritative ESP32 Environment

PlatformIO is the authoritative project-management, build, dependency,
test, upload, and environment system for all StackChan/CoreS3 firmware.

Use PlatformIO for:

-   project structure
-   board definitions
-   framework configuration
-   dependencies
-   build flags
-   compiler options
-   build environments
-   firmware compilation
-   firmware upload
-   serial monitoring
-   native tests
-   OTA environment
-   environment-specific configuration

Do not create a parallel Arduino IDE project. Do not depend on manually
installed Arduino libraries.

The authoritative firmware configuration file is:

`stackchan-firmware/platformio.ini`

Maintain at minimum:

### `cores3`

Normal CoreS3 development environment for build, USB upload, and serial
monitoring.

### `native`

Host-side unit tests, primarily for the LD2450 parser, protocol, and
pure C++ logic.

### `cores3_ota`

Add once OTA is implemented. If OTA unnecessarily complicates the first
successful build, treat it as Milestone 1.1 rather than blocking
Milestone 1.

Use PlatformIO dependency declarations. Pin important dependencies to
known versions or Git commits where appropriate, especially:

-   M5Unified
-   M5GFX
-   StackChan-BSP
-   ArduinoJson 7
-   links2004/WebSockets

Pin StackChan-BSP to a specific commit and document the chosen
revisions.

All documented firmware commands must use PlatformIO. The repository
must be reproducible by cloning it on another development machine and
running the documented PlatformIO commands.

------------------------------------------------------------------------

# Hardware

## StackChan

Target: official M5Stack StackChan body using CoreS3.

The user's unit uses:

-   two SCS0009 TTL serial-bus feedback servos
-   official StackChan servo electronics

Current documentation indicates the servo bus uses:

-   G6 = servo TX
-   G7 = servo RX
-   approximately 1 Mbaud

Use the official StackChan-BSP.

Before writing `MotionController`, inspect the exact pinned BSP revision
and verify/document:

-   servo initialization
-   UART instance
-   physical pins
-   baud rate
-   `move()` behavior
-   `lookAtNormalized()` behavior
-   angle units
-   angle limits
-   speed units
-   FreeRTOS/task behavior
-   synchronization behavior
-   `setAutoAngleSyncEnabled()`
-   torque-release behavior
-   servo holding behavior

Do not assume older examples have the same behavior as the pinned BSP.
The BSP's motion implementation may contain its own animation/motion
task; verify the exact behavior from the pinned source before depending
on it.

------------------------------------------------------------------------

# Servo Motion Ownership

There must be exactly one authoritative software path controlling servo
targets.

Only our `MotionController` may call the BSP motion API during normal
operation.

No factory/example idle behavior should independently move the servos.
No unrelated demo animation should run in parallel. Prevent hidden
factory/example automatic movement from fighting our controller.

Configure the project so automatic torque-release behavior does not
unexpectedly relinquish the head when the project expects it to hold its
pose. Verify the exact BSP API and mechanics rather than assuming a
particular implementation.

------------------------------------------------------------------------

# Servo Startup Safety

Do **not** automatically sweep the servos on every boot.

Default:

`BOOT_SERVO_SELF_TEST = false`

Normal startup should initialize the servos safely and leave the head
near its current or neutral position.

A servo self-test may be started through a CLI command, explicit build
configuration, or future calibration workflow.

Pi CLI command:

`selftest`

should request a controlled servo test.

All servo limits must be clamped to safe values.

------------------------------------------------------------------------

# LD2450 Wiring

Use CoreS3 PORT.C.

The current CoreS3 pin direction is:

-   G17 = CoreS3 TX
-   G18 = CoreS3 RX

Grove wire colors:

-   black = GND
-   red = 5 V
-   yellow = G17
-   white = G18

Correct wiring:

``` text
StackChan/CoreS3        HLK-LD2450
5V                ---> VCC
GND               ---> GND
G18 RX            <--- TX
G17 TX            ---> RX
```

Therefore:

`LD2450 TX → CoreS3 G18 RX`

`LD2450 RX ← CoreS3 G17 TX`

An earlier architectural brief had TX/RX reversed. Document that
discrepancy in `HARDWARE.md`.

The LD2450 UART uses:

-   256000 baud
-   8 data bits
-   no parity
-   1 stop bit
-   3.3 V UART logic

No level converter should be required for the UART data signals.

------------------------------------------------------------------------

# PORT.C Availability

Use this statement in the documentation:

> The StackChan/CoreS3 design exposes PORT.C on G17/G18 as an expansion
> interface. PORT.C will be used for the LD2450. Physical connector
> accessibility and 5 V power behavior will be verified on the actual
> unit during hardware bring-up.

Do not claim that the StackChan body occupies all external ports. Do not
redesign around PORT.C being unavailable unless physical testing proves
otherwise.

------------------------------------------------------------------------

# Radar Serial Abstraction

Do not hard-code "UART2" throughout the radar implementation.

Create a configurable abstraction such as `RadarSerial` with
authoritative settings:

-   RX = GPIO18
-   TX = GPIO17
-   baud = 256000
-   8N1

The serial hardware instance should remain configurable. `RadarTracker`
should consume a configured serial interface. The physical pins and baud
rate matter more than an Arduino-specific UART name.

------------------------------------------------------------------------

# Power

The 5 V supply on the Grove expansion port may require explicit
external-output enablement depending on the current M5Unified/CoreS3
power implementation.

Inspect the pinned source. Verify whether something such as
`M5.Power.setExtOutput(true)` or another supported method is required.
Do not guess.

If required:

-   perform it from one hardware-initialization module
-   document why
-   ensure it does not conflict with StackChan body power management

Record actual behavior in `HARDWARE.md`.

------------------------------------------------------------------------

# Pin Ownership Documentation

Create an authoritative pin-ownership table in `HARDWARE.md`.

Include at least:

-   G6/G7 --- StackChan servo bus
-   G17/G18 --- LD2450
-   display connections
-   touch connections
-   camera connections
-   I2S/audio pins
-   speaker/microphone-related pins
-   internal I2C
-   external Grove interfaces
-   any IO-expander-controlled functions

The purpose is to prevent future hardware conflicts when audio, camera,
sensors, and other peripherals are enabled.

------------------------------------------------------------------------

# Audio Architecture

Do **not** implement audio during Milestone 1.

However, document the future architecture with support for:

1.  Pi microphone + Pi speaker
2.  StackChan microphone + StackChan speaker
3.  Mixed routing

Hide future audio hardware behind an audio-I/O abstraction.

Reserve protocol concepts for speech state, audio state, mouth envelope,
and lip-sync data. Actual code comes later.

------------------------------------------------------------------------

# Repository Layout

``` text
~/stackchan-ai-companion/

README.md
ARCHITECTURE.md
HARDWARE.md
PROTOCOL.md
ROADMAP.md
CHANGELOG.md
.gitignore

.vscode/
    tasks.json
    settings.json
    extensions.json

shared/
    protocol/
        schemas/

docs/
    diagrams/
    wiring/
    screenshots/

tools/
    deploy_pi.sh
    pi_setup.sh
    fake_stackchan.py

stackchan-firmware/
    platformio.ini
    include/
        Config.h
        secrets.example.h
    src/
        main.cpp
    lib/
        HardwareInit/
        Protocol/
        RadarTracker/
        WebSocketBridge/
        MotionController/
        FaceEngine/
        GazeController/
            README.md
        ExpressionMixer/
            README.md
        BlinkEngine/
            README.md
        GestureEngine/
            README.md
        LipSync/
            README.md
        IdleBehaviour/
            README.md
    test/
        test_ld2450_parser/
        test_protocol/

pi-companion/
    pyproject.toml
    config/
        config.yaml
        personality.yaml
    src/
        companion/
            __init__.py
            assistant.py
            config.py
            cli.py
            stackchan/
                __init__.py
                protocol.py
                websocket.py
                state.py
            radar/
                __init__.py
                target_state.py
            services/
                __init__.py
                logging.py
                latency.py
            audio/
                __init__.py
            llm/
                __init__.py
            conversation/
                __init__.py
    tests/
```

Planned-but-unimplemented firmware modules should contain documentation
only where practical rather than unnecessary stub classes.

Keep `main.cpp` thin.

------------------------------------------------------------------------

# Secrets

Create:

`stackchan-firmware/include/secrets.example.h`

with examples for Wi-Fi SSID, Wi-Fi password, Raspberry Pi host,
WebSocket port, and OTA credentials later if needed.

Actual `secrets.h` must be ignored by Git. Do not commit real
credentials.

For the Pi, support environment variables for secrets/configuration
where appropriate.

------------------------------------------------------------------------

# Firmware Configuration

Keep hardware and timing configuration centralized in:

`stackchan-firmware/include/Config.h`

Do not scatter pins, baud rates, limits, timing intervals, update rates,
or thresholds through source files.

------------------------------------------------------------------------

# Non-Blocking Design

The ESP32 firmware must avoid blocking loops.

Everything should operate cooperatively and/or through carefully managed
tasks. Primary `loop()` behavior should remain responsive.

Radar parsing must not be delayed by display updates, WebSocket work,
servo commands, reconnect logic, or OTA polling.

Do not use long delays or busy waits.

------------------------------------------------------------------------

# Independent Update Rates

Do not use one universal update frequency.

Create separate configurable timing values for:

-   RADAR_READ
-   RADAR_PROCESS
-   PRESENCE_TELEMETRY_OCCUPIED
-   PRESENCE_TELEMETRY_EMPTY
-   GAZE_UPDATE
-   HEAD_UPDATE
-   DISPLAY_UPDATE
-   WEBSOCKET_TELEMETRY
-   heartbeat

The parser should drain whatever UART bytes are available during each
pass.

Servo writes should occur only when appropriate. Do not couple radar
frame reception to mechanical servo update frequency.

------------------------------------------------------------------------

# LD2450 Parser

Implement a custom `LD2450Parser`.

The parser must be pure C++ and must **not** depend on:

-   Arduino
-   HardwareSerial
-   M5Unified
-   Wi-Fi
-   FreeRTOS
-   StackChan

This allows it to run in the PlatformIO `native` environment.

The parser should accept arbitrary byte chunks.

Expected normal target-data framing includes:

``` text
AA FF 03 00
```

followed by the three target records and:

``` text
55 CC
```

Implement correct decoding of LD2450 target data, including its
signed/sign-magnitude coordinate representation according to the device
protocol.

The parser must:

-   accept a full frame
-   accept a frame one byte at a time
-   accept arbitrary chunk sizes
-   accept several frames in one input buffer
-   tolerate leading garbage
-   tolerate inter-frame garbage
-   detect malformed boundaries
-   recover from corrupt frames
-   recover from a corrupt footer
-   survive truncated frames
-   correctly decode all three targets
-   correctly decode positive coordinates
-   correctly decode negative coordinates
-   correctly represent empty target slots

Keep parsing deterministic. No baud auto-detection. No blocking reads.
No large external radar library unless a compelling reason is
discovered.

------------------------------------------------------------------------

# RadarTracker

`RadarTracker` is the hardware-facing layer.

It may depend on the configured serial interface, Arduino timing, and
ESP32 framework.

Responsibilities:

-   drain serial bytes
-   feed bytes to LD2450Parser
-   maintain latest valid frame
-   maintain target data
-   maintain diagnostics
-   provide latest targets to other firmware modules

Do not put high-level target selection logic here. Milestone 2 will
introduce more sophisticated target selection.

------------------------------------------------------------------------

# Milestone 1 Active Target

For M1 only:

`active_target = nearest valid target`

Mark this behavior clearly as provisional.

Do not build sophisticated selection yet.

Milestone 2 will implement persistence, hysteresis, speaker/conversation
locking, tracking state, reacquisition, and predictive behavior.

------------------------------------------------------------------------

# Radar Diagnostics

Maintain at least:

-   `bytes_received`
-   `valid_frames`
-   `invalid_frames`
-   `resync_count`
-   `last_frame_ms`
-   `last_frame_age_ms`
-   `frame_rate_hz`
-   `detected_target_count`

Expose useful diagnostics in serial logs, status display, and protocol
`diag` response/message.

Radar state should include:

-   OK
-   STALE
-   NO DATA

Choose sensible configurable thresholds.

------------------------------------------------------------------------

# Radar Parser Native Tests

Create comprehensive native tests.

At minimum test:

1.  single valid frame
2.  frame fragmented byte-by-byte
3.  multiple frames in one input buffer
4.  leading garbage
5.  garbage between frames
6.  corrupt footer
7.  truncated frame
8.  recovery after corruption
9.  positive X/Y coordinates
10. negative X/Y coordinates
11. empty target slots
12. all three targets populated

Also test parser statistics where appropriate.

Use PlatformIO native tests:

`pio test -d stackchan-firmware -e native`

------------------------------------------------------------------------

# Temporary StatusView

Milestone 1 should use the CoreS3 display as an engineering/debug
display.

This is temporary and will eventually be replaced by the procedural
face.

Implement `FaceEngine/StatusView`.

Use sprite buffering where appropriate to avoid flicker.

Display at least:

-   Wi-Fi state
-   IP address
-   WebSocket state
-   WebSocket RTT
-   radar state
-   radar frame rate
-   valid radar frame count
-   target count
-   active target number
-   active X/Y
-   top-down plot of all three radar targets

The target plot should be useful for walking around in front of the
sensor and validating coordinates.

------------------------------------------------------------------------

# MotionController

Create one `MotionController`.

It is the only normal writer to the StackChan BSP Motion interface.

Responsibilities:

-   servo safety
-   command clamping
-   motion ownership
-   target rate limiting
-   explicit head commands
-   later gaze integration
-   self-test command

Do not create multiple modules writing to the BSP independently.

------------------------------------------------------------------------

# Motion Ownership

Define:

``` text
AUTO_TRACK
MANUAL_GAZE
MANUAL_HEAD
```

Reserve:

``` text
GESTURE
CALIBRATION
```

Only one subsystem owns the base head target at a time. Future gestures
may apply temporary offsets rather than replacing the entire motion
architecture.

------------------------------------------------------------------------

# `look` vs `head`

These have intentionally different semantics.

## `look`

Represents a gaze/attention target.

Normalized range:

-   x = -1.0 left to +1.0 right
-   y = -1.0 down to +1.0 up

Example:

``` json
{
  "v": 1,
  "type": "look",
  "x": -0.35,
  "y": 0.10
}
```

`look` must never mean raw servo position.

Eventually GazeController will convert this into eye movement first,
delayed head movement, and eye recentering as the head catches up.

During M1, implement only a simple placeholder mapping through a future
GazeController seam.

Receiving `look` should put MotionOwner into `MANUAL_GAZE`.

## `head`

Explicit physical head pose used for diagnostics, calibration,
development, and manual override.

Example:

``` json
{
  "v": 1,
  "type": "head",
  "yaw_deg": 15.0,
  "pitch_deg": 8.0,
  "speed": 0.5
}
```

Receiving `head` should put MotionOwner into `MANUAL_HEAD`.

Do not merge `head` and `look` internally.

------------------------------------------------------------------------

# Raspberry Pi WebSocket Topology

The Raspberry Pi runs the WebSocket server. StackChan is the WebSocket
client.

Reasons:

-   Pi is the central orchestrator
-   Pi has the stable network endpoint
-   ESP reconnect logic is straightforward
-   test clients can connect
-   simulation is straightforward

StackChan should automatically reconnect using sensible backoff. Avoid
tight reconnect loops.

------------------------------------------------------------------------

# Protocol v1

Create an explicit versioned protocol.

Base envelope:

``` json
{
  "v": 1,
  "type": "message_type",
  "seq": 123,
  "t_ms": 123456
}
```

Rules:

-   unknown fields are ignored
-   unknown message types are ignored safely
-   unknown messages must not crash either endpoint
-   unknown messages must not disconnect the socket
-   protocol must be forward-expandable

Add `request_id` only where request/response correlation is useful. Do
not add it to high-rate telemetry unless necessary.

------------------------------------------------------------------------

# Protocol Handshake

StackChan sends `hello`.

Include:

-   protocol minimum version
-   protocol maximum version
-   firmware version
-   hardware identity
-   capabilities

Pi responds with `hello_ack`.

If protocol versions are incompatible:

-   log the problem
-   fail gracefully
-   do not crash/reboot continuously

------------------------------------------------------------------------

# M1 Protocol Messages

Implement:

-   hello
-   hello_ack
-   ping
-   pong
-   presence
-   state
-   diag
-   get_diag
-   look
-   head
-   auto
-   selftest

Reserve/document for later but do **not** implement behavior yet:

-   emotion
-   gesture
-   speech
-   audio_start
-   audio_stop
-   audio_level
-   mouth
-   mouth_envelope

------------------------------------------------------------------------

# Presence Telemetry

When at least one target exists: approximately 5 Hz.

When empty: approximately 1 Hz.

Both must be configurable.

Do **not** send every LD2450 radar frame to the Pi under normal
operation.

Presence should contain all three target slots and the provisional
active target.

Example:

``` json
{
  "v": 1,
  "type": "presence",
  "seq": 42,
  "t_ms": 1234567,
  "active_target": 0,
  "targets": [
    {
      "valid": true,
      "x_mm": -420,
      "y_mm": 1830,
      "speed_cm_s": 4
    },
    {
      "valid": false
    },
    {
      "valid": false
    }
  ]
}
```

Leave a future raw/debug radar streaming mode for later.

------------------------------------------------------------------------

# Heartbeat

Implement ping/pong.

Measure WebSocket round-trip time, log RTT, and show RTT on StatusView.

This is the first latency metric for the project.

------------------------------------------------------------------------

# Raspberry Pi Backend

Use Python 3.11+ unless current Raspberry Pi distribution constraints
require something newer.

Use asyncio.

Expected runtime dependencies:

-   websockets
-   PyYAML

Development dependencies:

-   pytest
-   pytest-asyncio
-   ruff
-   jsonschema

Avoid unnecessary frameworks.

------------------------------------------------------------------------

# Pi Package Structure

Create:

``` text
pi-companion/src/companion/

assistant.py
config.py
cli.py

stackchan/
    protocol.py
    websocket.py
    state.py

radar/
    target_state.py

services/
    logging.py
    latency.py

audio/
    __init__.py

llm/
    __init__.py

conversation/
    __init__.py
```

Later feature packages should remain placeholders/documentation-only
during M1.

------------------------------------------------------------------------

# Pi CLI

Implement an asynchronous stdin CLI.

Commands:

``` text
status
ping
diag
look <x> <y>
head <yaw_deg> <pitch_deg> [speed]
auto
selftest
quit
```

Semantics:

-   `look x y` → sends `look` → StackChan enters `MANUAL_GAZE`
-   `head yaw pitch` → sends explicit `head` → StackChan enters
    `MANUAL_HEAD`
-   `auto` → returns to `AUTO_TRACK`
-   `selftest` → requests controlled servo test
-   `diag` → requests current diagnostic information

Do not add external CLI dependencies unless needed.

------------------------------------------------------------------------

# Pi State Tracking

Maintain current StackChan state on the Pi.

Include at minimum:

-   connected/disconnected
-   handshake state
-   firmware version
-   capabilities
-   protocol version
-   last message time
-   RTT
-   latest radar presence
-   latest diagnostic state
-   motion owner
-   current head state if available

------------------------------------------------------------------------

# Pi Configuration

Create:

`pi-companion/config/config.yaml`

and placeholder:

`pi-companion/config/personality.yaml`

No personality is implemented in M1.

Support environment overrides.

Reserve configuration such as `CLAUDE_MODEL` for later milestones. Do
not implement Claude yet.

------------------------------------------------------------------------

# Logging and Latency Infrastructure

Implement structured logging.

Create `services/latency.py` with a lightweight named-mark tracker.

It should eventually be capable of measuring:

-   voice detection
-   STT start/end
-   Claude request
-   Claude first token
-   TTS request
-   first audio
-   StackChan movement

For M1 actually use it for:

-   WebSocket request
-   pong/RTT
-   connection timing
-   command-response timing where applicable

Allow JSONL output where useful.

------------------------------------------------------------------------

# JSON Schema

Under `shared/protocol/schemas/`, create JSON Schemas for protocol
messages.

Use them from Pi-side tests.

Keep schemas readable and aligned with `PROTOCOL.md`.

Do not make runtime firmware parsing depend on full JSON-Schema
validation.

------------------------------------------------------------------------

# Fake StackChan

Create `tools/fake_stackchan.py`.

It should be able to:

-   connect to the Pi WebSocket server
-   send hello
-   receive hello_ack
-   send presence telemetry
-   respond to ping
-   receive look
-   receive head
-   receive auto
-   receive selftest
-   return diagnostics where appropriate

Use it to test the full Pi path without real hardware.

------------------------------------------------------------------------

# End-to-End Development Test

On the development Mac:

1.  Start the Raspberry Pi companion service locally.
2.  Start `fake_stackchan.py`.
3.  Confirm handshake.
4.  Confirm presence telemetry.
5.  Confirm ping/pong.
6.  Confirm RTT measurement.
7.  Use CLI `look`.
8.  Verify the fake client receives it.
9.  Use CLI `head`.
10. Verify the fake client receives it.
11. Use `diag`.
12. Verify response.
13. Use `auto`.
14. Verify ownership change.

Automate what reasonably can be automated.

------------------------------------------------------------------------

# OTA

OTA is desirable early because future facial and tracking development
will require frequent firmware uploads.

Prefer ArduinoOTA unless the current StackChan/CoreS3 stack provides a
more appropriate officially supported mechanism.

If it integrates cleanly during M1, implement `cores3_ota`.

If it introduces unnecessary complexity before the first successful
firmware build, move it to Milestone 1.1.

OTA processing must remain non-blocking.

When an OTA update begins:

-   stop initiating new servo motion
-   put the head into a safe hold/torque state supported by the BSP
-   pause radar processing if required
-   close or suspend WebSocket cleanly
-   perform update
-   reboot normally

Verify exact servo/torque behavior from the pinned BSP.

Document OTA workflow.

------------------------------------------------------------------------

# Documentation

Create and maintain:

## README.md

Include:

-   project purpose
-   system overview
-   hardware
-   software architecture
-   current milestone
-   current capabilities
-   quick start
-   build
-   test
-   Pi startup
-   simulator usage
-   hardware status clearly marked UNVERIFIED until tested

## ARCHITECTURE.md

Include:

-   Claude / Pi / StackChan / radar responsibility split
-   fast local reflex path
-   slower cognitive path
-   data flows
-   WebSocket architecture
-   timing concepts
-   future speech pipeline
-   future audio routing
-   rationale for local radar/head control

## HARDWARE.md

Include:

-   exact LD2450 wiring
-   Grove colors
-   voltage levels
-   radar UART configuration
-   servo bus
-   servo types
-   BSP revision
-   power behavior
-   PORT.C details
-   earlier TX/RX discrepancy
-   pin ownership table
-   physical-test warnings
-   verified vs unverified items

## PROTOCOL.md

Include:

-   envelope
-   versioning
-   compatibility rules
-   hello/ack
-   ping/pong
-   presence
-   state
-   diag
-   look
-   head
-   auto
-   selftest
-   reserved future messages
-   JSON examples

## ROADMAP.md

Document Milestones 1--8 and future functionality.

## CHANGELOG.md

Start at `0.1.0` and describe the Milestone 1 foundation.

------------------------------------------------------------------------

# Roadmap

## Milestone 1 --- Foundation

Current milestone:

-   project structure
-   hardware init
-   radar
-   WebSocket
-   Pi backend
-   tests
-   diagnostics

## Milestone 2 --- Spatial Attention Engine

Do not reduce this simply to "head tracking."

It should include:

-   target persistence
-   target selection
-   conversational target lock
-   hysteresis
-   reacquisition
-   target-loss state machine
-   radar smoothing
-   velocity-aware filtering
-   predictive tracking
-   gaze target
-   eye-leading-head behavior
-   head following
-   eye recentering
-   servo dead zones
-   natural look-away / return behavior

Potential state machine:

``` text
NO_TARGET
TARGET_ACQUIRED
FOLLOWING
TEMPORARILY_LOST
REACQUIRING
RELEASED
```

## Milestone 3 --- Procedural Face

Implement:

-   procedural eyes
-   pupils
-   eyelids
-   blinking
-   micro-saccades
-   mouth
-   expression interpolation
-   idle behavior
-   eye/head coordination

Avoid relying only on static GIF expressions.

## Milestone 4 --- Raspberry Pi Speech Foundation

Implement:

-   audio input
-   VAD
-   STT
-   listening states
-   audio output
-   TTS
-   interruption handling foundation

## Milestone 5 --- Audio / Lip Sync

Implement:

-   selected final microphone path
-   selected speaker path
-   mouth envelope
-   viseme or phoneme support where practical
-   audio synchronization

## Milestone 6 --- Claude

Implement:

-   Anthropic API
-   streaming
-   configurable Claude model
-   assistant prompt/personality
-   conversation context
-   high-level emotional metadata

Claude is online/API-based. There is no requirement for an offline/local
Claude model.

## Milestone 7 --- Streaming Low-Latency Interaction

Pipeline should overlap:

``` text
speech recognition
Claude streaming
TTS synthesis
audio playback
facial animation
emotion updates
```

Do not wait for full LLM responses before beginning speech.

## Milestone 8 --- Personality and Memory

Add:

-   emotional continuity
-   richer gestures
-   contextual behavior
-   persistent memory
-   preferences
-   recent conversation summaries
-   tool integration

------------------------------------------------------------------------

# Later Expansion

Prepare architecture for, but do not implement yet:

-   StackChan camera
-   face detection
-   face recognition
-   speaker identification
-   multimodal Claude input
-   object recognition
-   home automation
-   MCP tools
-   calendar integration
-   weather
-   smart-home state
-   additional sensors

------------------------------------------------------------------------

# Future Face/Emotion Design Direction

Do not implement during M1, but preserve architecture for it.

The final face should be procedural and parameterized.

Potential continuous emotional dimensions:

-   valence
-   arousal
-   attention
-   confidence
-   curiosity
-   amusement
-   concern
-   surprise
-   skepticism
-   affection
-   confusion
-   excitement

Claude should send high-level semantic intent. It should never control
pixels or servo angles directly.

Later, something conceptually like:

``` json
{
  "emotion": {
    "valence": 0.65,
    "arousal": 0.45,
    "attention": 0.95,
    "curiosity": 0.75,
    "amusement": 0.25
  },
  "gesture": "curious_tilt"
}
```

would be interpreted locally by StackChan.

The procedural face should later control independent parameters such as:

-   eye width
-   eye height
-   eye openness
-   pupil X
-   pupil Y
-   pupil size
-   eyelid shape
-   asymmetry
-   mouth shape
-   mouth openness
-   blink type
-   gaze target
-   micro-saccades
-   head tilt

Expressions should blend smoothly rather than switching abruptly.

------------------------------------------------------------------------

# Future Natural Tracking Behavior

Preserve the ability to implement this behavior:

When the user moves left:

``` text
0 ms
eyes move left

100–250 ms
head begins moving left

head catches up

eyes gradually return closer to center
```

Eyes and head must not move as one rigid unit.

This is a core behavioral goal.

------------------------------------------------------------------------

# Coding Rules

For all code:

1.  Keep modules cohesive.
2.  Keep `main.cpp` thin.
3.  Avoid duplicate logic.
4.  Avoid blocking operations.
5.  Centralize hardware settings.
6.  Do not silently change pin assignments.
7.  Do not silently change protocol semantics.
8.  Add useful logging.
9.  Handle Wi-Fi failure gracefully.
10. Handle WebSocket failure gracefully.
11. Handle malformed messages safely.
12. Do not crash on unknown protocol fields/types.
13. Keep pure logic unit-testable.
14. Keep hardware code separate from parsers/state machines.
15. Prefer measured performance over premature optimization.
16. Pin important dependencies.
17. Maintain documentation as implementation changes.
18. Update CHANGELOG for significant changes.
19. Do not claim physical hardware functionality was verified unless
    actually tested.
20. Inspect current code before rewriting an already-working subsystem.

------------------------------------------------------------------------

# Git

Initialize a Git repository.

Do not create a commit unless explicitly requested.

Create an appropriate `.gitignore`.

Ignore:

-   secrets
-   PlatformIO build output
-   Python virtual environments
-   Python caches
-   editor-local files where appropriate
-   generated logs
-   credentials

Do not ignore source-controlled VS Code project configuration.

------------------------------------------------------------------------

# Verification

Run all software-side checks possible without physical hardware.

## Firmware build

``` bash
pio run -d stackchan-firmware -e cores3
```

The firmware must compile.

## Firmware native tests

``` bash
pio test -d stackchan-firmware -e native
```

Run the complete LD2450 parser test set and protocol tests.

## Pi environment

Create a virtual environment, install package/development dependencies,
then run from the appropriate Pi project context:

``` bash
ruff check .
pytest
```

## End-to-End Simulation

Run:

-   Pi companion
-   fake StackChan

Verify:

-   WebSocket connection
-   hello
-   hello_ack
-   telemetry
-   ping/pong
-   RTT
-   `look`
-   `head`
-   `auto`
-   `diag`
-   `selftest` request flow

------------------------------------------------------------------------

# Hardware Status

Anything requiring physical hardware must be marked `UNVERIFIED` until
the user tests it.

Do not claim you physically verified:

-   firmware upload
-   screen rendering
-   servo direction
-   servo limits
-   servo power
-   actual PORT.C accessibility
-   PORT.C 5 V behavior
-   LD2450 UART stream
-   LD2450 coordinate orientation
-   Wi-Fi on the actual device
-   Pi ↔ actual StackChan communication
-   OTA upload

------------------------------------------------------------------------

# Hardware Bring-Up Checklist

At the end of Milestone 1, provide a precise ordered checklist that
minimizes risk.

The order should be approximately:

1.  Inspect wiring with power off.
2.  Verify LD2450 VCC/GND polarity.
3.  Verify TX/RX crossover.
4.  Power StackChan without LD2450 if useful.
5.  Flash firmware over USB.
6.  Confirm serial boot logs.
7.  Confirm display StatusView.
8.  Confirm servo initialization without sweep.
9.  Run servo self-test manually.
10. Verify motion directions.
11. Verify motion limits.
12. Connect/power LD2450.
13. Confirm radar bytes received.
14. Confirm valid frames.
15. Confirm target count.
16. Walk in front of radar and verify top-down plot.
17. Verify X/Y orientation.
18. Confirm Wi-Fi.
19. Start Pi service.
20. Confirm WebSocket connection.
21. Confirm RTT.
22. Test `look`.
23. Test `head`.
24. Test `auto`.
25. Test `diag`.
26. Deploy Pi service to Raspberry Pi 5.
27. Test StackChan ↔ Pi on the real network.
28. Test OTA only after normal USB operation is confirmed.

Adjust the exact checklist to match the implemented code.

------------------------------------------------------------------------

# Acceptance Criteria

Milestone 1 is complete from the software-development side when:

1.  The CoreS3 firmware builds under PlatformIO.
2.  Native LD2450 parser tests pass.
3.  Native protocol tests pass.
4.  Raspberry Pi tests pass.
5.  Ruff passes.
6.  `fake_stackchan.py` completes the protocol handshake.
7.  Presence telemetry works in simulation.
8.  Ping/pong and RTT work.
9.  CLI commands reach the simulated StackChan.
10. Documentation matches the implementation.
11. No important ESP32 path contains a blocking loop.
12. Hardware-dependent claims are marked UNVERIFIED.
13. A detailed hardware bring-up checklist is supplied.
14. Exact commands for building, testing, flashing, running the Pi
    backend, and running the simulator are supplied.
15. The repository can be reproduced from source using PlatformIO and
    the documented Python setup.

------------------------------------------------------------------------

# First Task

Begin by inspecting whether:

`~/stackchan-ai-companion`

already exists.

If it does not exist, create it.

Then:

1.  Initialize Git.
2.  Create the repository structure.
3.  Create all six core documentation files:
    -   README.md
    -   ARCHITECTURE.md
    -   HARDWARE.md
    -   PROTOCOL.md
    -   ROADMAP.md
    -   CHANGELOG.md
4.  Create the PlatformIO firmware project.
5.  Verify the current StackChan-BSP/API from its pinned source before
    implementing MotionController.
6.  Create the pure C++ LD2450 parser.
7.  Create its native tests.
8.  Create RadarTracker.
9.  Create MotionController.
10. Create StatusView.
11. Create Wi-Fi/WebSocket client support.
12. Create protocol v1.
13. Create the Raspberry Pi Python package.
14. Create the WebSocket server.
15. Create the CLI.
16. Create diagnostics/latency infrastructure.
17. Create `fake_stackchan.py`.
18. Create Pi tests.
19. Run all software-side builds/tests.
20. Fix failures until the software-side acceptance criteria are met.
21. Do not claim untested physical behavior as working.

Do not start Claude, STT, TTS, facial-expression, camera, gesture, or
memory implementation.

------------------------------------------------------------------------

# Completion Report

When finished, provide a concise but complete report containing:

## Implemented

List what actually exists and works in software.

## Verification Results

Include:

-   PlatformIO build result
-   PlatformIO native-test result
-   Python test result
-   Ruff result
-   simulator integration result

## Hardware Items Still UNVERIFIED

List each one.

## Exact Commands

Provide copy/paste commands for:

-   firmware build
-   firmware USB upload
-   serial monitor
-   native tests
-   Pi setup
-   Pi tests
-   Pi backend launch
-   fake StackChan launch
-   OTA upload if implemented

## Hardware Bring-Up Checklist

Provide the ordered checklist.

## Issues / Deviations

Explain any places where:

-   current library APIs differ from the specification
-   documentation differs from assumptions
-   dependencies required changes
-   hardware facts remain uncertain

Do not silently work around discrepancies.

## Next Step

Recommend Milestone 2 as the next implementation stage:

**Spatial Attention Engine**

including:

-   target selection
-   persistence
-   conversational lock
-   hysteresis
-   smoothing
-   predictive tracking
-   eye-leading-head behavior
-   gaze/head differential
-   reacquisition

Do not start Milestone 2 until Milestone 1 has been reviewed and
physically tested.
