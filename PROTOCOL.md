# Pi ↔ StackChan protocol

**Current version: 1.** JSON Schemas (the machine-checked contract) live in
[`shared/protocol/schemas/`](shared/protocol/schemas), and examples in
[`shared/protocol/examples/`](shared/protocol/examples). The Pi test suite
validates every example, every Pi-generated command, and all simulator traffic
against the schemas.

Implementations:
- Firmware: [`stackchan-firmware/lib/Protocol`](stackchan-firmware/lib/Protocol)
- Pi: [`pi-companion/src/companion/stackchan/protocol.py`](pi-companion/src/companion/stackchan/protocol.py)
- Simulator: [`companion/sim/fake_stackchan.py`](pi-companion/src/companion/sim/fake_stackchan.py)

## Transport

- One persistent **WebSocket**. The Raspberry Pi is the **server**; the StackChan is the **client**.
- URL: `ws://<pi-host>:8765/stackchan` (port and path are configurable on both sides). Other paths are rejected with close code 1008.
- Text frames, one JSON object per frame, UTF-8, at most **1024 bytes** (the firmware drops larger inbound messages and counts them in `rx_dropped`).
- The StackChan reconnects automatically with **exponential backoff** (0.5 s doubling to 10 s, reset on success).
- WebSocket-level heartbeat: 5 s ping, 3 s timeout, disconnect after 2 misses.
- **One StackChan session at a time.** A newer connection replaces an older one, which covers stale sockets after a Wi-Fi drop.

## Envelope

Every message carries:

```json
{ "v": 1, "type": "presence", "seq": 42, "t_ms": 61200 }
```

| Field | Meaning |
|---|---|
| `v` | Protocol version the sender speaks |
| `type` | Message type (below) |
| `seq` | Per-connection, per-sender counter starting at 1 |
| `t_ms` | Sender's monotonic clock in ms (uptime on the StackChan). Never compare clocks across devices |
| `request_id` | **Optional.** Set only when the sender wants a correlated reply. Replies echo it. Never set on high-rate telemetry |

## Compatibility rules

1. **Unknown fields are ignored.** Adding an optional field is always backward compatible.
2. **Unknown message types are ignored.** They never cause an error or a disconnect.
   - If an unknown command carries a `request_id`, the StackChan answers `ack` with `ok:false, error:"unsupported"`.
3. **Version negotiation:** `hello` carries `proto_min`/`proto_max`. The Pi picks the highest common version and returns it in `hello_ack.proto`.
   - With no common version: `hello_ack.accepted = false`, `error: "protocol_mismatch"`, then close code 1002.
4. A **breaking change** (renaming or removing a field, changing semantics or units) requires a new protocol version, a schema update, a PROTOCOL.md update, and a CHANGELOG entry.
5. Types reserved for later milestones (`emotion`, `gesture`, `speech`, `mouth`, `audio_*`) are accepted and ignored by Milestone 1 firmware.

## Session sequence

```
StackChan                                   Pi
   |---- WebSocket connect /stackchan ------>|
   |---- hello {device_id, fw, proto_min/max, caps} ->|
   |<--- hello_ack {accepted, proto} --------|
   |---- state, diag ----------------------->|   immediately after hello_ack
   |---- presence (5 Hz occupied / 1 Hz empty) ->|
   |---- state + diag (1 Hz) --------------->|
   |<--> ping / pong (each side, ~every 2 s)  |
   |<--- look / head / auto / selftest / get_diag (request_id) |
   |---- ack / diag (same request_id) ------>|
```

The StackChan sends no telemetry until it receives `hello_ack` with `accepted: true`.

## StackChan → Pi

### `hello`
```json
{"v":1,"type":"hello","seq":1,"t_ms":5230,"device_id":"stackchan-a1b2c3","fw":"0.1.0",
 "proto_min":1,"proto_max":1,"caps":["radar_ld2450","head_scs0009","status_view","ota"]}
```

### `presence`
Summarized radar state:
- **~5 Hz** while at least one target is present, **~1 Hz** when empty (`PRESENCE_TELEMETRY_*_RATE_HZ`).
- Never one message per radar frame.
- Top-level `x_mm`/`y_mm`/`speed_cm_s` describe the active target. They're omitted when `active_target` is −1.
- `list` holds every valid target: `id` is the LD2450 slot (0–2) and `res_mm` is the sensor's distance resolution.
- `provisional: true` means `active_target` comes from the Milestone 1 placeholder policy (nearest target). Milestone 2 replaces it with real selection and hysteresis.
- When the radar is STALE or NO_DATA, presence reports 0 targets.

```json
{"v":1,"type":"presence","seq":42,"t_ms":61200,"targets":2,"active_target":0,"provisional":true,
 "x_mm":-420,"y_mm":1830,"speed_cm_s":4,
 "list":[{"id":0,"x_mm":-420,"y_mm":1830,"speed_cm_s":4,"res_mm":360},
         {"id":2,"x_mm":1250,"y_mm":3100,"speed_cm_s":0,"res_mm":360}]}
```

Coordinates:
- `y_mm` is the distance in front of the sensor.
- `x_mm` is lateral, with the sign normalized by the firmware (`RADAR_X_SIGN`) so that **+x = the robot's right** once calibrated (see HARDWARE.md).

### `state`
Sent at ~1 Hz and right after `hello_ack`.

| Field | Meaning |
|---|---|
| `owner` | Current head owner: `AUTO_TRACK`, `MANUAL_GAZE`, `MANUAL_HEAD`, `GESTURE`, or `CALIBRATION` |
| `head` | Last commanded pose in the project convention |
| `torque` | Whether servo torque is on |
| `tracking` | Stays `false` until radar tracking drives the head (Milestone 2) |
| `speaking` | Stays `false` until Milestone 5 |

```json
{"v":1,"type":"state","seq":44,"t_ms":62210,"tracking":false,"speaking":false,"owner":"MANUAL_HEAD",
 "selftest":false,"ota":false,"torque":true,"head":{"yaw_deg":15.0,"pitch_deg":8.0},
 "wifi_rssi":-54,"uptime_ms":62210,"free_heap":201344}
```

### `diag`
Sent at ~1 Hz, and immediately in reply to `get_diag` (echoing `request_id`).

`radar.status` values:
- `OK`: a valid frame arrived within `RADAR_STALE_MS` (500 ms).
- `STALE`: frames have arrived before, but none recently.
- `NO_DATA`: no valid frame since boot.

`last_frame_age_ms` and `rtt_ms` are `null` until known.

```json
{"v":1,"type":"diag","seq":45,"t_ms":62215,
 "radar":{"status":"OK","bytes_received":18630,"valid_frames":621,"invalid_frames":1,"resync_count":2,
          "last_frame_age_ms":38,"frame_rate_hz":10.0,"detected_target_count":2},
 "link":{"ws_connects":1,"rtt_ms":14,"tx_dropped":0,"rx_dropped":0}}
```

| Radar field | Meaning |
|---|---|
| `bytes_received` | All bytes read from the LD2450 UART |
| `valid_frames` | Frames with a correct header and footer |
| `invalid_frames` | Header matched but the footer didn't (corrupt or truncated frame) |
| `resync_count` | Times the parser lost sync and hunted for a header (counted once per loss) |
| `frame_rate_hz` | Valid frames per second over the last 1 s window |
| `detected_target_count` | Valid targets in the latest frame (0 when not OK) |

### `ack`
The reply to any command that carried a `request_id`. `for` is the command type.

```json
{"v":1,"type":"ack","seq":47,"t_ms":33010,"request_id":"pi-6","for":"selftest","ok":false,"error":"busy_or_suspended"}
```

Errors:
- `invalid_fields`: a required field is missing or not a finite number.
- `busy_or_suspended`: the self-test is already running, or OTA is in progress.
- `unsupported`: the type is unknown or reserved.

## Pi → StackChan

### `hello_ack`
```json
{"v":1,"type":"hello_ack","seq":1,"t_ms":12,"accepted":true,"proto":1,"server":"pi-companion","server_version":"0.1.0"}
```

### `look`: gaze / attention target
A **direction of attention**, normalized. It is **not** a servo angle.
- `x`: −1 = far left … +1 = far right (robot's frame).
- `y`: −1 = down … +1 = up.

The StackChan's `GazeController` decides how the eyes and head realize it:
- **Milestone 1:** the head alone, mapped to ±60° yaw / ±20° pitch around neutral.
- **Milestone 2+:** eyes first, then the head follows and the eyes recentre.

Takes head ownership: **MANUAL_GAZE**. The Pi must never stream `look` as a high-rate control loop.

```json
{"v":1,"type":"look","seq":9,"t_ms":30500,"x":-0.35,"y":0.10,"request_id":"pi-3"}
```

### `head`: explicit head pose
For diagnostics, calibration, and explicit overrides.
- `yaw_deg > 0` = the robot's right; `pitch_deg > 0` = up.
- `speed` ranges 0…1 (default 0.5).
- The pose is clamped to the firmware soft limits.

Takes head ownership: **MANUAL_HEAD**.

```json
{"v":1,"type":"head","seq":10,"t_ms":31000,"yaw_deg":15.0,"pitch_deg":8.0,"speed":0.5,"request_id":"pi-4"}
```

### `auto`
Return head ownership to **AUTO_TRACK**. In Milestone 1 AUTO_TRACK holds the current pose; radar-driven tracking arrives in Milestone 2.

### `selftest`
Start the non-blocking servo self-test: small, slow moves around neutral, run as the **CALIBRATION** owner. The previous owner is restored afterwards. It's refused while already running or during OTA.

### `get_diag`
Request an immediate `diag` (with `request_id`).

## Both directions: `ping` / `pong`
The receiver answers `ping` with `pong`, echoing `request_id` and copying the ping's `t_ms` into `echo_t_ms`. The sender computes RTT on its own clock.
- The Pi pings every `ping_interval_s` (2 s).
- The StackChan pings every 2 s and shows the RTT on screen.

```json
{"v":1,"type":"ping","seq":48,"t_ms":64000,"request_id":"sc-12"}
{"v":1,"type":"pong","seq":20,"t_ms":40010,"request_id":"sc-12","echo_t_ms":64000}
```

## Reserved for later milestones (not implemented)

Drafts only. Their fields may change before they're implemented, and they'll get schemas then.

| Type | Direction | Milestone | Purpose (draft) |
|---|---|---|---|
| `emotion` | Pi → SC | 3 / 6 | Continuous emotion parameters (`valence`, `arousal`, `attention`, `confidence`, `curiosity`, `amusement`, …) for the ExpressionMixer |
| `gesture` | Pi → SC | 8 | `{name, intensity}`: head gesture applied as an offset over the base pose |
| `speech` | Pi → SC | 5 | `{state: "start"|"stop"}`: speaking state for the face and attention |
| `mouth` | Pi → SC | 5 | Mouth amplitude / viseme stream for lip-sync |
| `audio_*` | both | 5 | Audio streaming, only if the audio routing puts the mic or speaker on the StackChan |
| raw radar mode | SC → Pi | later | Optional per-frame radar dump for diagnostics |

## Changing the protocol

1. Update the firmware (`lib/Protocol`) and the Pi (`protocol.py`) together.
2. Update or add the schema and an example in `shared/protocol/`.
3. Update this file and `CHANGELOG.md`.
4. Run `pio test -e native` and `pytest`. The schema tests catch drift between the implementations.
