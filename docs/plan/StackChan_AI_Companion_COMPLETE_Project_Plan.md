# StackChan AI Companion --- Complete Project Plan and Claude Code Master Prompt

## Project Goal

Create a complete personal AI desktop companion at:

`~/stackchan-ai-companion`

The system combines:

-   M5Stack StackChan / CoreS3
-   Official M5Stack StackChan body
-   Two SCS0009 TTL serial-bus feedback servos
-   Raspberry Pi 5
-   HLK-LD2450 24 GHz mmWave human-tracking radar
-   StackChan/CoreS3 camera in later milestones
-   microphone and speaker/audio path in later milestones
-   Anthropic Claude API as the conversational/reasoning LLM
-   VS Code as the primary IDE
-   PlatformIO as the authoritative StackChan/CoreS3 firmware
    environment
-   Python on Raspberry Pi 5
-   Git for source control

The objective is not merely a talking chatbot in a robot shell. The
finished StackChan should behave like a responsive physical companion:

-   notice a person locally and quickly
-   orient its eyes before moving its head
-   follow naturally rather than mechanically
-   maintain conversational attention
-   blink and make micro-saccades
-   show visible emotional reactions appropriate to the conversation
-   speak with low perceived latency
-   begin responding before a complete LLM response has been generated
-   coordinate speech, facial expression, gaze, head movement, and
    gestures
-   remain visually alive while Claude or network services are busy
-   eventually recognize familiar people and use multimodal input
-   support tools and external services later without making the
    real-time embodiment dependent on cloud latency

Claude is an online/API-based model. There is no requirement to run
Claude weights locally.

------------------------------------------------------------------------

# Core Architecture

The project must maintain four clearly separated responsibility layers.

## 1. Claude --- Cognition

Claude provides:

-   language generation
-   reasoning
-   conversational context
-   semantic interpretation
-   high-level emotional intent
-   high-level gesture intent
-   later tool-use decisions

Claude must not directly control:

-   servo angles
-   individual eye coordinates
-   radar filtering
-   blink timing
-   pixel-level facial rendering
-   high-frequency motion loops

Claude should communicate semantic intent, not mechanical instructions.

Example future semantic behavior packet:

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

StackChan interprets these locally.

## 2. Raspberry Pi 5 --- Orchestration

The Pi is the central service layer.

Responsibilities eventually include:

-   WebSocket server
-   speech recognition
-   voice activity detection
-   TTS
-   Claude API
-   conversation state
-   short-term and persistent memory
-   personality configuration
-   high-level behavioral state
-   audio streaming
-   latency instrumentation
-   tool integration
-   camera/multimodal orchestration where appropriate

The Pi should not become a high-frequency servo or gaze controller.

## 3. StackChan / CoreS3 --- Embodiment

StackChan owns fast physical behavior.

Responsibilities eventually include:

-   LD2450 input
-   spatial target tracking
-   gaze
-   eye animation
-   blinking
-   head motion
-   procedural face
-   gestures
-   lip-sync
-   idle behavior
-   immediate reactions
-   local interpolation of emotional parameters
-   safe servo control

The robot should remain physically responsive even when Claude is still
thinking.

## 4. LD2450 --- Spatial Reflex Layer

The radar supplies low-latency human position data.

The primary fast path is:

`LD2450 → CoreS3 → Spatial Attention → Eyes/Head`

Do not route every radar frame through:

`LD2450 → Pi → network → CoreS3`

before StackChan can react.

The Pi receives summarized spatial/presence state rather than
controlling the fast reflex loop.

------------------------------------------------------------------------

# Development Environment

## VS Code

VS Code is the primary IDE for the complete project.

Maintain useful project configuration in `.vscode/`.

Provide tasks where appropriate for:

-   firmware build
-   firmware upload
-   serial monitor
-   firmware clean
-   native tests
-   Pi tests
-   Pi service
-   fake StackChan
-   OTA upload
-   formatting/linting

## PlatformIO

PlatformIO is the authoritative environment for all StackChan/CoreS3
firmware.

Use PlatformIO for:

-   project structure
-   board definitions
-   framework configuration
-   dependencies
-   compiler configuration
-   build flags
-   firmware compilation
-   upload
-   serial monitoring
-   native tests
-   OTA environments
-   environment-specific configuration

Do not create a parallel Arduino IDE project.

Do not rely on manually installed Arduino libraries.

Primary configuration:

`stackchan-firmware/platformio.ini`

Maintain:

-   `cores3`
-   `native`
-   `cores3_ota` when OTA is enabled

Pin important dependencies and the StackChan-BSP to known
revisions/commits.

All firmware build/test/upload documentation must use PlatformIO.

------------------------------------------------------------------------

# Repository Layout

Use this overall monorepo structure and evolve it as milestones require:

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
        SpatialAttention/
        GazeController/
        FaceEngine/
        ExpressionMixer/
        BlinkEngine/
        GestureEngine/
        LipSync/
        IdleBehaviour/

    test/
        test_ld2450_parser/
        test_protocol/
        test_spatial_attention/
        test_expression_mixer/

pi-companion/
    pyproject.toml

    config/
        config.yaml
        personality.yaml

    src/
        companion/
            assistant.py
            config.py
            cli.py

            stackchan/
                protocol.py
                websocket.py
                state.py

            radar/
                target_state.py

            audio/
            speech/
            llm/
            conversation/
            memory/
            personality/
            tools/
            multimodal/
            services/

    tests/
```

Do not create unnecessary stub implementation classes before their
milestone. Documentation-only placeholders are acceptable.

Keep `main.cpp` thin.

------------------------------------------------------------------------

# Hardware Foundation

## Servo Bus

Target hardware is the official M5Stack StackChan body with two SCS0009
TTL serial-bus feedback servos.

Current documentation indicates:

-   G6 = servo TX
-   G7 = servo RX
-   approximately 1 Mbaud

Use the official StackChan-BSP.

Before depending on BSP behavior, inspect and pin the actual revision.

Verify:

-   servo initialization
-   UART instance
-   pins
-   baud
-   angle units
-   angle limits
-   speed semantics
-   `move()`
-   `lookAtNormalized()`
-   synchronization
-   FreeRTOS/task behavior
-   torque behavior
-   automatic torque release
-   servo holding behavior

Only the project's `MotionController` may normally write servo targets.

No factory/example idle animation may compete with it.

Default:

`BOOT_SERVO_SELF_TEST = false`

Self-test must be explicit.

## LD2450 Wiring

CoreS3 PORT.C:

-   G17 = CoreS3 TX
-   G18 = CoreS3 RX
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

`LD2450 TX → G18`

`LD2450 RX ← G17`

Radar UART:

-   256000 baud
-   8N1
-   3.3 V UART logic

Use a configurable `RadarSerial` abstraction rather than hard-coding an
Arduino UART number throughout the radar subsystem.

PORT.C is electrically supported. Physical accessibility and 5 V
behavior must be confirmed on the actual unit.

Verify the current M5Unified/CoreS3 power implementation before using
`M5.Power.setExtOutput(true)` or equivalent.

Maintain an authoritative pin-ownership table in `HARDWARE.md`.

------------------------------------------------------------------------

# Protocol Principles

Protocol envelope:

``` json
{
  "v": 1,
  "type": "message_type",
  "seq": 123,
  "t_ms": 123456
}
```

Rules:

-   explicit protocol versioning
-   ignore unknown fields
-   safely ignore unknown message types
-   never disconnect merely because a future field appears
-   optional `request_id` for request/response operations
-   no unnecessary request IDs on high-rate telemetry
-   document every message in `PROTOCOL.md`
-   maintain JSON Schemas under `shared/protocol/schemas/`

Initial and future message families include:

-   hello / hello_ack
-   ping / pong
-   state
-   presence
-   diag / get_diag
-   look
-   head
-   auto
-   selftest
-   emotion
-   gesture
-   listening
-   speech
-   speech_start
-   speech_end
-   audio_level
-   mouth
-   mouth_envelope
-   camera/multimodal state later

------------------------------------------------------------------------

# Motion Semantics

Maintain strict separation between gaze and physical head pose.

## `look`

Normalized attention target:

-   x = -1 left to +1 right
-   y = -1 down to +1 up

It is not a servo angle.

Eventually it drives:

-   eyes first
-   delayed head motion
-   eye recentering as head catches up

## `head`

Explicit physical head pose for:

-   diagnostics
-   calibration
-   development
-   manual override

Use degrees and normalized speed at the protocol boundary.

## Motion Ownership

At minimum:

``` text
AUTO_TRACK
MANUAL_GAZE
MANUAL_HEAD
GESTURE
CALIBRATION
```

Only one subsystem owns the base head target at a time.

Gestures should eventually apply controlled temporary offsets rather
than creating a second competing servo controller.

------------------------------------------------------------------------

# Complete Milestone Plan

# Milestone 1 --- Foundation and Hardware/Network Bring-Up

## Objective

Build a reproducible technical foundation and prove all essential
hardware/network paths before adding intelligence.

## Implement

### Repository

-   Git repository
-   complete monorepo skeleton
-   VS Code configuration
-   PlatformIO configuration
-   Python package
-   core documentation
-   test infrastructure

### StackChan Hardware

-   CoreS3 initialization
-   display initialization
-   official StackChan-BSP integration
-   safe servo initialization
-   `MotionController`
-   explicit self-test
-   no automatic boot sweep
-   no competing idle motion

### LD2450

Implement pure-C++ `LD2450Parser`.

It must not depend on:

-   Arduino
-   HardwareSerial
-   M5Unified
-   Wi-Fi
-   FreeRTOS

Support:

-   fragmented frames
-   multiple frames per buffer
-   garbage
-   corrupt frames
-   resynchronization
-   all three targets
-   signed coordinates
-   empty targets

Diagnostics:

-   bytes_received
-   valid_frames
-   invalid_frames
-   resync_count
-   last_frame_ms
-   last_frame_age_ms
-   frame_rate_hz
-   detected_target_count

For M1 only:

`active_target = nearest valid target`

Mark this provisional.

### StatusView

Temporary engineering display showing:

-   Wi-Fi
-   IP
-   WebSocket state
-   RTT
-   radar OK/STALE/NO DATA
-   radar FPS
-   valid frames
-   target count
-   active target
-   X/Y
-   top-down plot of all three targets

### Networking

Pi runs WebSocket server.

StackChan is client.

Implement:

-   reconnect/backoff
-   handshake
-   ping/pong
-   RTT
-   presence telemetry
-   diagnostics
-   manual gaze/head commands

Presence:

-   approximately 5 Hz occupied
-   approximately 1 Hz empty
-   configurable
-   never send every radar frame normally

### Pi CLI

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

### Simulator

`tools/fake_stackchan.py`

Test:

-   handshake
-   telemetry
-   ping/pong
-   commands
-   diagnostics

### OTA

Implement in M1 if straightforward; otherwise M1.1.

### M1 Tests

Parser tests:

1.  valid frame
2.  byte-by-byte fragmentation
3.  multiple frames
4.  leading garbage
5.  inter-frame garbage
6.  corrupt footer
7.  truncation
8.  recovery
9.  positive coordinates
10. negative coordinates
11. empty targets
12. all three targets

Also:

-   protocol tests
-   Python tests
-   schema tests
-   WebSocket simulator integration
-   Ruff

## M1 Acceptance

-   firmware builds under PlatformIO
-   native tests pass
-   Pi tests pass
-   simulator works
-   docs match code
-   no blocking real-time path
-   physical claims remain UNVERIFIED until tested

Do not proceed to M2 until M1 has been reviewed and physically brought
up.

------------------------------------------------------------------------

# Milestone 2 --- Spatial Attention Engine

## Objective

Make StackChan appear aware of where the user is, rather than merely
mapping radar coordinates to servo angles.

This is the foundation of natural embodiment.

## Implement `SpatialAttention`

Responsibilities:

-   maintain tracks for up to three LD2450 targets
-   target persistence
-   target scoring
-   active target selection
-   hysteresis
-   conversational target lock
-   temporary target loss
-   reacquisition
-   release
-   target switching
-   velocity-aware filtering
-   predictive tracking

Suggested state model:

``` text
NO_TARGET
TARGET_ACQUIRED
FOLLOWING
TEMPORARILY_LOST
REACQUIRING
RELEASED
```

## Target Selection

LD2450 identifies targets, not people.

Initial scoring may use:

-   nearest plausible target
-   continuity with previous target
-   target persistence
-   position history
-   current conversational target
-   movement consistency
-   later speaking activity
-   later camera identity

Do not rapidly jump between targets.

## Filtering

Add:

-   coordinate smoothing
-   configurable dead zones
-   velocity estimation
-   acceleration rejection where appropriate
-   prediction over short intervals
-   servo-friendly filtering

Avoid excessive smoothing that makes StackChan feel delayed.

## Gaze/Head Differential

Natural tracking sequence:

``` text
person moves
↓
eyes move first
↓
100–250 ms later head starts
↓
head catches up
↓
eyes recenter toward neutral
```

Do not make eyes and head move as one rigid unit.

## Natural Attention

Support future behavior such as:

-   direct gaze
-   short glance
-   look-away
-   return-to-speaker
-   curious tracking
-   brief anticipatory movement
-   subtle head lead/lag

## M2 Diagnostics

Expose:

-   current attention state
-   active track
-   target score
-   target age
-   lock state
-   filtered coordinates
-   velocity
-   predicted coordinates
-   gaze target
-   head target

## M2 Tests

Host-test pure tracking logic where practical.

Simulate:

-   single moving person
-   stationary person
-   target disappearance
-   reappearance
-   crossing targets
-   nearer distractor
-   target jitter
-   brief radar dropout
-   sustained target loss

## M2 Acceptance

StackChan should visually appear to watch/follow a person naturally
using radar alone.

Do not proceed to rich facial personality until spatial attention is
stable.

------------------------------------------------------------------------

# Milestone 3 --- Procedural Face and Local Life

## Objective

Replace the engineering display with a procedural animated face that
feels continuously alive.

Do not build the primary expression system from a collection of static
GIFs.

## FaceEngine

Create a continuously rendered procedural face.

Support parameters such as:

-   eye width
-   eye height
-   eye openness
-   pupil X/Y
-   pupil size
-   eyelid position/curvature
-   squint
-   asymmetry
-   mouth width
-   mouth openness
-   mouth curvature
-   head-relative gaze
-   optional eyebrow/upper-eye geometry

## BlinkEngine

Support:

-   normal blink
-   slow blink
-   double blink
-   asymmetric blink
-   sleepy blink
-   emotional blink-rate modulation

Blink timing must contain controlled randomness.

## Eye Behavior

Implement:

-   micro-saccades
-   radar-driven gaze
-   direct gaze
-   glance
-   look-away
-   return
-   thinking gaze
-   attention shifts

## Mouth

Initial procedural shapes:

-   neutral
-   smile
-   open smile
-   frown
-   surprised O
-   small O
-   talking
-   asymmetric
-   skeptical
-   concerned

Prepare for later viseme/phoneme control.

## ExpressionMixer

Use continuous emotional parameters rather than only named expressions.

Potential dimensions:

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
-   tiredness

Blend smoothly.

## IdleBehaviour

When not speaking, StackChan should still appear alive.

Implement:

-   spontaneous blinks
-   micro-saccades
-   occasional double blink
-   subtle breathing-like motion
-   small head repositioning
-   look-around
-   awareness when someone enters radar range
-   wake-up response
-   reduced activity after long inactivity
-   optional sleepy state

Avoid repetitive obvious loops.

## M3 Acceptance

With no Pi conversation active, StackChan should still appear awake,
attentive, and organic.

------------------------------------------------------------------------

# Milestone 4 --- Raspberry Pi Speech Foundation

## Objective

Give the Pi a low-latency duplex speech pipeline independent of Claude
so audio can be optimized separately.

## Audio Abstraction

Support configurable routing:

1.  Pi mic + Pi speaker
2.  StackChan mic + StackChan speaker
3.  mixed configuration

Do not couple the conversation architecture to one hardware route.

## Input

Implement:

-   microphone capture
-   audio buffering
-   VAD
-   speech-start detection
-   speech-end detection
-   configurable silence thresholds
-   noise handling

## STT

Choose and integrate a low-latency speech-to-text solution appropriate
to the Pi/network architecture.

Requirements:

-   streaming or incremental recognition where practical
-   partial transcript support where useful
-   timestamps/latency metrics
-   interruption-safe state handling

## Listening State

StackChan should receive immediate local state changes such as:

-   listening
-   hearing speech
-   processing

It should visually acknowledge speech immediately rather than waiting
for Claude.

## TTS Foundation

Integrate a TTS abstraction with:

-   streaming/chunked output where supported
-   low first-audio latency
-   cancellation
-   queue management
-   voice configuration

Claude is not yet required for this milestone; use test phrases and
loopback/test commands.

## M4 Acceptance

The Pi can reliably hear speech, produce transcripts, synthesize speech,
and drive StackChan listening/speaking states with measured latency.

------------------------------------------------------------------------

# Milestone 5 --- Audio Output, Lip-Sync and Speaking Embodiment

## Objective

Coordinate generated speech with StackChan's mouth, face, and head.

## Finalize Audio Routing

Select the preferred physical microphone/speaker architecture after
measuring:

-   latency
-   audio quality
-   echo
-   complexity
-   network overhead
-   CoreS3 resource usage

Document alternatives.

## LipSync

Implement one or more levels:

### Level 1

Amplitude/envelope-driven mouth movement.

### Level 2

Phoneme/viseme timing if supported by the selected TTS service.

Prefer Level 2 when it does not significantly increase response latency.

## Speaking Behavior

Coordinate:

-   mouth
-   blink suppression/modulation
-   gaze
-   small head movement
-   expression
-   phrase boundaries
-   emphasis

Avoid constant mechanical bobbing.

## Interruption

Prepare for barge-in:

-   user begins speaking
-   current TTS can stop
-   mouth animation stops
-   StackChan changes to listening
-   conversation pipeline resets cleanly

## M5 Acceptance

StackChan visibly appears to be speaking the generated audio rather than
merely playing sound.

------------------------------------------------------------------------

# Milestone 6 --- Claude Conversational Brain

## Objective

Integrate Anthropic Claude as the online conversational LLM.

Claude is accessed via API.

Do not attempt to install Claude model weights locally.

## Claude Service

Implement:

-   Anthropic API client
-   configurable model
-   streaming responses
-   retry/backoff
-   timeout handling
-   cancellation
-   conversation context
-   system/personality prompt
-   token/context management

## Behavioral Metadata

Claude should provide semantic behavioral information without delaying
speech.

Potential fields:

-   emotional state
-   attention
-   conversational intent
-   gesture suggestion
-   speaking style

Do not require the entire response to be wrapped in one giant JSON
object before speech can start.

Separate/parallelize metadata extraction if needed.

## Fast Perceived Response

When user speech begins:

1.  StackChan reacts locally immediately.
2.  VAD/STT run.
3.  partial/final transcript reaches conversation engine.
4.  Claude request starts.
5.  Claude streams tokens.
6.  sentence/phrase chunks go to TTS.
7.  audio starts before Claude finishes.
8.  expression/gesture metadata updates asynchronously.
9.  StackChan continues local eye/head behavior throughout.

## M6 Acceptance

A user can have a natural spoken conversation with Claude through
StackChan, with streaming output and coordinated physical reactions.

------------------------------------------------------------------------

# Milestone 7 --- Streaming, Latency Optimization and Emotional Synchronization

## Objective

Optimize the entire interaction pipeline for low perceived latency and
coherent physical behavior.

## Instrumentation

Measure:

-   VAD start
-   speech end
-   STT partial
-   STT final
-   Claude request start
-   Claude first token
-   first complete TTS chunk
-   TTS request
-   first audio
-   StackChan emotion update
-   StackChan mouth start
-   gesture start

Log JSONL traces for analysis.

## Overlap Pipeline

Do not serialize the entire pipeline.

Desired overlap:

``` text
user speaking
    ↓
incremental STT
    ↓
Claude streaming
    ↓
phrase/sentence chunking
    ↓
TTS streaming/chunking
    ↓
audio playback

Meanwhile:
radar tracking continues
face animation continues
emotion updates continue
mouth animation continues
```

## Emotional Synchronization

Avoid emotional reactions arriving after the spoken phrase they belong
to.

Support:

-   anticipatory expression
-   phrase-level emotion
-   emphasis
-   surprise timing
-   amusement timing
-   concern
-   thinking state
-   confidence/uncertainty cues

## Gesture Timing

Gesture engine should support:

-   small nod
-   large nod
-   double nod
-   shake
-   tiny shake
-   head tilt left/right
-   curious tilt
-   recoil/surprise
-   lean toward speaker
-   look away
-   return

Gestures must coexist with the spatial attention base pose.

## M7 Acceptance

The system should feel responsive even when total cloud round-trip
latency is not zero because local embodiment and streaming hide much of
the delay.

------------------------------------------------------------------------

# Milestone 8 --- Personality, Memory and Contextual Behavior

## Objective

Turn the functioning assistant into a persistent personal companion.

## Personality

Create configurable personality data separate from hard-coded logic.

Include:

-   speaking style
-   preferred verbosity
-   humor level
-   curiosity
-   emotional expressiveness
-   gesture intensity
-   idle activity
-   voice configuration
-   social behavior

## Memory

Design memory layers such as:

-   immediate conversation state
-   recent conversation summary
-   persistent user preferences
-   people/familiarity
-   important facts
-   project/task context

Memory must be selectively retrieved rather than dumping all history
into every Claude request.

## Emotional Continuity

StackChan should not reset to emotionally neutral after every sentence.

Maintain slowly decaying internal state such as:

-   valence
-   arousal
-   engagement
-   curiosity
-   concern
-   fatigue/sleepiness

Claude may influence this state, but StackChan/Pi own its continuity.

## Contextual Behavior

Examples:

-   remembers prior conversation topic
-   recognizes return after absence
-   becomes attentive when approached
-   quiets after inactivity
-   behaves differently while listening vs thinking
-   reacts to interruption
-   maintains conversational target

## M8 Acceptance

The assistant has persistent behavioral continuity and useful memory
without making interactions feel scripted.

------------------------------------------------------------------------

# Milestone 9 --- Camera, Face Detection and Identity Fusion

## Objective

Combine radar with visual perception so StackChan knows not just where a
person is, but potentially who they are.

## Camera

Use the StackChan/CoreS3 camera where practical.

Add:

-   face detection
-   face location
-   optional face recognition
-   visual presence confirmation
-   head/face pose cues where feasible

## Sensor Fusion

Radar remains valuable because it works without relying entirely on
vision.

Fuse:

-   radar position
-   camera face position
-   target continuity
-   conversational state
-   speaking activity

Do not discard radar just because camera tracking exists.

## Identity

Potential future identity model:

-   unknown person
-   known person
-   active speaker
-   current conversational partner

Treat recognition uncertainty explicitly.

## M9 Acceptance

StackChan can more reliably keep attention on the correct person in
multi-person situations.

------------------------------------------------------------------------

# Milestone 10 --- Speaker Identification and Multimodal Conversation

## Objective

Improve multi-person interaction and give Claude useful visual context.

## Speaker Identification

Where practical, add:

-   direction/speaking activity cues
-   speaker identification
-   conversational speaker lock

Use this to strengthen target selection.

## Multimodal Claude

Allow selected camera observations/images to be sent to Claude when
useful.

Do not continuously stream unnecessary camera data to the cloud.

Use explicit triggers such as:

-   user asks "what is this?"
-   object/person context is needed
-   visual interaction mode enabled

## M10 Acceptance

Claude can use relevant visual context while StackChan maintains
real-time local tracking independently.

------------------------------------------------------------------------

# Milestone 11 --- Tools, MCP and Smart-Home Integration

## Objective

Allow the assistant to perform useful actions beyond conversation.

Potential integrations:

-   MCP tools
-   Home Assistant/HomeKit bridges where appropriate
-   calendar
-   reminders
-   weather
-   timers
-   music
-   local services
-   project information
-   smart-home state

Tool execution belongs primarily on the Pi/service layer.

StackChan provides visible feedback such as:

-   thinking
-   working
-   success
-   uncertainty
-   failure

Never block local gaze/face animation while a tool is executing.

## M11 Acceptance

StackChan can safely invoke configured tools while remaining
conversationally and physically responsive.

------------------------------------------------------------------------

# Milestone 12 --- Polish, Reliability and Deployment

## Objective

Turn the prototype into a robust always-available appliance.

## Reliability

Add:

-   systemd service(s)
-   automatic restart
-   watchdog strategy
-   network recovery
-   Wi-Fi recovery
-   WebSocket recovery
-   Claude/API failure handling
-   STT/TTS failure handling
-   radar failure handling
-   safe degraded modes

## Deployment

Automate:

-   Pi setup
-   dependency installation
-   service configuration
-   firmware build
-   firmware USB upload
-   OTA
-   configuration backup

## Diagnostics

Provide:

-   health status
-   version information
-   latency summary
-   radar health
-   network state
-   audio state
-   Claude state
-   uptime
-   errors

## Configuration

Avoid recompiling firmware for normal personality/service configuration
where possible.

## M12 Acceptance

The system can run for extended periods, recover from routine failures,
and be maintained without manually reconstructing the environment.

------------------------------------------------------------------------

# Future Optional Extensions

After the planned milestones, architecture may support:

-   additional mmWave sensors
-   touch interaction
-   proximity sensors
-   environmental sensors
-   wake-word processing
-   local fallback commands
-   offline limited-function mode
-   richer speaker recognition
-   multiple StackChan units
-   room-to-room presence
-   HomeKit/Home Assistant integration
-   music/media control
-   calendar/reminders
-   custom MCP servers
-   object recognition
-   custom accessories

Do not allow optional extensions to compromise the core real-time
architecture.

------------------------------------------------------------------------

# Procedural Face Design Requirements

The eventual face must support independent control of:

-   eye width
-   eye height
-   eye openness
-   pupil X/Y
-   pupil size
-   eyelid curvature
-   squint
-   asymmetry
-   mouth width
-   mouth openness
-   mouth curvature
-   optional eyebrow/upper-eye geometry

Blink types:

-   normal
-   slow
-   double
-   asymmetric
-   sleepy

Eye behaviors:

-   micro-saccade
-   direct gaze
-   radar tracking
-   glance
-   thinking look
-   look-away
-   return-to-speaker

Mouth shapes:

-   neutral
-   smile
-   open smile
-   frown
-   surprised O
-   small O
-   talking
-   asymmetric
-   skeptical
-   concerned

Later add viseme/phoneme mapping.

------------------------------------------------------------------------

# Natural Head/Gaze Behavior

A core project requirement is differential eye/head motion.

Example:

``` text
Person moves left

0 ms:
Eyes begin looking left.

100–250 ms:
Head begins rotating left.

As head approaches target:
Eyes progressively move back toward center.

When aligned:
Head carries most of the physical orientation while eyes retain small natural offsets.
```

Add:

-   dead zones
-   acceleration limits
-   smoothing
-   prediction
-   occasional natural gaze variation

Avoid robotic simultaneous eye/head movement.

------------------------------------------------------------------------

# Real-Time Rules

Throughout all milestones:

1.  Radar parsing must remain responsive.
2.  Servo control must remain safe.
3.  Face rendering must not block radar processing.
4.  Network reconnects must not freeze the UI.
5.  Claude latency must not freeze the robot.
6.  TTS must not freeze spatial tracking.
7.  Camera processing must not freeze motion.
8.  Tool calls must not freeze embodiment.
9.  Use queues/state snapshots where appropriate.
10. Measure before optimizing.

------------------------------------------------------------------------

# Coding Rules

1.  Keep modules cohesive.
2.  Keep `main.cpp` thin.
3.  Centralize hardware configuration.
4.  Do not silently change pins.
5.  Do not silently change protocol semantics.
6.  Avoid blocking operations.
7.  Keep parsers and algorithms host-testable where possible.
8.  Separate hardware adapters from pure logic.
9.  Use explicit ownership for servo control.
10. Handle malformed network messages safely.
11. Handle Wi-Fi loss.
12. Handle Pi loss.
13. Handle cloud API loss.
14. Maintain useful diagnostics.
15. Pin important dependencies.
16. Update documentation as implementation changes.
17. Update CHANGELOG.
18. Do not claim physical verification that did not occur.
19. Preserve backward compatibility where reasonable.
20. Inspect current implementation before rewriting working code.
21. Prefer small milestone-scoped changes over premature implementation
    of later features.

------------------------------------------------------------------------

# Documentation

Maintain:

## README.md

User/developer overview, setup, current status, build/test instructions.

## ARCHITECTURE.md

Authoritative responsibility split, data flows, local reflex path, cloud
path, concurrency, latency model.

## HARDWARE.md

Wiring, pins, voltages, BSP details, power, peripherals,
verified/unverified state.

## PROTOCOL.md

All protocol messages, examples, version rules.

## ROADMAP.md

All milestones in this master plan with current status.

## CHANGELOG.md

Versioned project changes.

------------------------------------------------------------------------

# Git and Secrets

Initialize Git.

Do not commit unless explicitly requested during initial bootstrap.

Ignore:

-   secrets
-   credentials
-   PlatformIO build output
-   Python virtual environments
-   caches
-   generated logs
-   local-only files

Keep useful `.vscode` project files under source control.

Never commit API keys.

------------------------------------------------------------------------

# Milestone Execution Rule

Implement milestones sequentially.

For each milestone:

1.  Review the current repository.
2.  Review prior milestone acceptance status.
3.  Update the implementation plan.
4.  Implement only the current milestone.
5.  Add/update tests.
6.  Run tests.
7.  Fix failures.
8.  Update documentation.
9.  Update CHANGELOG.
10. Produce a completion report.
11. Identify physical tests requiring the user.
12. Mark untested hardware behavior `UNVERIFIED`.
13. Stop before implementing the next milestone.

Do not automatically continue into the next milestone without review.

------------------------------------------------------------------------

# Initial Milestone 1 Hardware Bring-Up

After M1 software completion, provide an ordered physical checklist
approximately:

1.  Inspect wiring with power off.
2.  Verify LD2450 VCC/GND polarity.
3.  Verify TX/RX crossover.
4.  Power StackChan without radar if useful.
5.  Flash firmware via USB.
6.  Confirm serial logs.
7.  Confirm StatusView.
8.  Confirm servo initialization without sweep.
9.  Run self-test manually.
10. Verify servo direction.
11. Verify limits.
12. Connect LD2450.
13. Verify radar bytes.
14. Verify valid frames.
15. Verify targets.
16. Walk in front of radar.
17. Validate top-down plot.
18. Validate coordinate orientation.
19. Connect Wi-Fi.
20. Start Pi service.
21. Confirm WebSocket.
22. Confirm RTT.
23. Test `look`.
24. Test `head`.
25. Test `auto`.
26. Test diagnostics.
27. Deploy Pi service to Raspberry Pi 5.
28. Test real Pi ↔ StackChan link.
29. Test OTA only after USB operation is proven.

Adjust according to actual implementation.

------------------------------------------------------------------------

# Initial Task --- Start Milestone 1 Only

Begin by inspecting whether:

`~/stackchan-ai-companion`

already exists.

If not, create it.

Then:

1.  Initialize Git.
2.  Create repository structure.
3.  Create/update README.md.
4.  Create/update ARCHITECTURE.md.
5.  Create/update HARDWARE.md.
6.  Create/update PROTOCOL.md.
7.  Create/update ROADMAP.md with all milestones from this master plan.
8.  Create/update CHANGELOG.md.
9.  Create PlatformIO project.
10. Pin and inspect StackChan-BSP.
11. Implement pure-C++ LD2450 parser.
12. Implement parser native tests.
13. Implement RadarTracker.
14. Implement HardwareInit.
15. Implement MotionController.
16. Implement temporary StatusView.
17. Implement Wi-Fi/WebSocket client.
18. Implement Protocol v1.
19. Create Pi Python package.
20. Implement Pi WebSocket server.
21. Implement Pi CLI.
22. Implement diagnostics/latency infrastructure.
23. Implement fake StackChan.
24. Implement Pi tests.
25. Run PlatformIO firmware build.
26. Run PlatformIO native tests.
27. Run Ruff.
28. Run Pytest.
29. Run end-to-end simulator test.
30. Fix failures.
31. Update docs to match actual implementation.
32. Produce Milestone 1 completion report.
33. Stop.

Do not implement Milestone 2 or later yet.

------------------------------------------------------------------------

# Milestone Completion Report Format

After every milestone, report:

## Implemented

What was actually created or changed.

## Verification Results

Exact build/test/lint/simulation results.

## Hardware Items Still UNVERIFIED

Every physical assumption still requiring testing.

## Exact Commands

Copy/paste commands for build, upload, monitor, tests, services,
simulator, OTA where applicable.

## Hardware/User Test Checklist

Ordered physical tests.

## Issues / Deviations

Any mismatch between planned APIs, documentation, dependencies, or
actual hardware/library behavior.

Do not silently work around discrepancies.

## Next Milestone

Describe the next milestone and why it follows, but do not begin it
without review.

------------------------------------------------------------------------

# Final Vision

The completed system should behave as one coordinated companion rather
than a collection of independent demos.

The desired interaction is:

``` text
User enters radar range
        ↓
StackChan notices locally
        ↓
eyes orient
        ↓
head follows naturally
        ↓
user speaks
        ↓
StackChan immediately shows listening attention
        ↓
Pi performs streaming speech recognition
        ↓
Claude begins streaming a response
        ↓
first useful phrase goes to TTS
        ↓
StackChan's expression anticipates the response
        ↓
audio begins
        ↓
mouth follows speech
        ↓
head/eyes continue tracking independently
        ↓
emotion and gestures evolve with the conversation
        ↓
conversation finishes
        ↓
StackChan returns smoothly to attentive idle behavior
```

The essential architectural principle is:

**Claude thinks.\
The Raspberry Pi orchestrates.\
StackChan embodies.\
The LD2450 provides fast spatial awareness.**

Preserve that separation throughout the project.
