# Pi ↔ device protocol (StackChan head, body display)

**Current version: 1.** JSON Schemas (the machine-checked contract) live in
[`shared/protocol/schemas/`](shared/protocol/schemas), and examples in
[`shared/protocol/examples/`](shared/protocol/examples). The Pi test suite
validates every example, every Pi-generated command, and all simulator traffic
against the schemas.

Implementations:
- Firmware (head and body): [`shared/firmware/Protocol`](shared/firmware/Protocol), tested by `pio test -d stackchan-firmware -e native -f test_protocol` (the body's enum mapping is also checked by `pio test -d p4-body-firmware -e native`)
- Pi: [`pi-companion/src/companion/stackchan/protocol.py`](pi-companion/src/companion/stackchan/protocol.py) and the multi-device server [`websocket.py`](pi-companion/src/companion/stackchan/websocket.py)
- Simulators: [`fake_stackchan.py`](pi-companion/src/companion/sim/fake_stackchan.py) (head) and [`fake_body.py`](pi-companion/src/companion/sim/fake_body.py) (body display)
- Body firmware (ESP32-P4): [`p4-body-firmware/src/App.cpp`](p4-body-firmware/src/App.cpp) (Milestone 1.2; builds, not yet verified on hardware). It answers head-only commands (`look`, `head`, `auto`, `selftest`, `get_diag`) with `ok:false, error:"unsupported"`

## Devices and roles

| Role | Device | Embodies |
|---|---|---|
| `head` | M5Stack StackChan (CoreS3) | Face, gaze, head motion; radar processing (the LD2450 is wired to the head, or to the body, which forwards its frames) |
| `body` | ESP32-P4X-Function-EV-Board with a 7" display | Body animation, information cards, two keycaps (talk, privacy) |

Every device connects to the **same** URL and announces its role in `hello`. A `hello` **without** a
`role` is the head: StackChan firmware written before roles existed keeps working unchanged.

## Transport

- One persistent **WebSocket per device**. The Raspberry Pi is the **server**; every device is a **client**.
- URL: `ws://<pi-host>:8765/stackchan` (port and path are configurable on both sides). Other paths are rejected with close code 1008.
- Text frames, one JSON object per frame, UTF-8, **at most 1023 bytes** (the firmware drops inbound messages of 1024 bytes or more and counts them in `rx_dropped`; the Pi refuses to send them).
- Devices reconnect automatically with **exponential backoff** (0.5 s doubling to 10 s, reset on success).
- WebSocket-level heartbeat: 5 s ping, 3 s timeout, disconnect after 2 misses.
- **One session per role.** An accepted `hello` replaces any session with the **same role or the same `device_id`**, which covers stale sockets after a Wi-Fi drop; its pending requests fail. Head and body sessions coexist.
- A connection that sends no `hello` within `hello_timeout_s` (5 s) is closed with code 1008. Messages before `hello` are ignored.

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
   - With an unknown `role`: `hello_ack.accepted = false`, `error: "unknown_role"`, then close code 1008.
4. A **breaking change** (renaming or removing a field, changing semantics or units) requires a new protocol version, a schema update, a PROTOCOL.md update, and a CHANGELOG entry.
5. Types a device does not implement yet are accepted and ignored. The head firmware ignores `audio_*`; it shows `emotion` on its basic face (since 2026-09-25). Audio does not use this link (see *Audio link*).
6. A message type sent by the wrong role (for example `presence` from the body) is ignored by the Pi and logged once.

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

Body display:

```
Body (ESP32-P4)                              Pi
   |---- WebSocket connect /stackchan ------>|
   |---- hello {device_id, role:"body", fw, proto_min/max, caps} ->|
   |<--- hello_ack {accepted, proto, role} --|
   |---- body_state ------------------------>|   immediately after hello_ack, then ~1 Hz
   |<--> ping / pong (each side, ~every 2 s)  |
   |<--- emotion (broadcast, no request_id) --|
   |<--- display_show / display_clear (request_id) |
   |---- ack (same request_id) ------------->|
   |---- touch / button / privacy (events) ->|
```

## Head (StackChan) → Pi

### `hello`
Sent by every device. `role` is optional (`head` or `body`); the StackChan firmware omits it.

```json
{"v":1,"type":"hello","seq":1,"t_ms":5230,"device_id":"stackchan-a1b2c3","fw":"0.1.0",
 "proto_min":1,"proto_max":1,"caps":["radar_ld2450","head_scs0009","status_view","ota"]}
```

M1.4: `name` (the device's network name; its certificate is for `<name>.local`) and `csr` (a certificate signing
request, base64 DER, EC P-256) for pairing; see "Pairing and the TLS link".

### `presence`
Summarized radar state:
- **~5 Hz** while at least one target is present, **~1 Hz** when empty (`PRESENCE_TELEMETRY_*_RATE_HZ`).
- Never one message per radar frame.
- Top-level `x_mm`/`y_mm`/`speed_cm_s` describe the active target. They're omitted when `active_target` is −1.
- `list` holds every valid target: `id` is the LD2450 slot (0–2) and `res_mm` is the sensor's distance resolution.
- `provisional: true` means `active_target` is the placeholder choice (the nearest target in this frame). While following is switched on (`track`), it is `false` and `active_target` is the slot of the person the attention chose (−1 if that person is not in this frame).
- When the radar is STALE or NO_DATA, presence reports 0 targets.
- `calibrated: true` once a `radar_cal` is saved on the head; `x_mm`/`y_mm` are then body coordinates.
  Each `list` item also carries `rx_mm`/`ry_mm`, the raw sensor coordinates, which the calibration routine
  measures with. Older firmware sends neither; its `x_mm`/`y_mm` were raw.

```json
{"v":1,"type":"presence","seq":42,"t_ms":61200,"targets":2,"active_target":0,"provisional":true,
 "x_mm":-420,"y_mm":1830,"speed_cm_s":4,
 "list":[{"id":0,"x_mm":-420,"y_mm":1830,"speed_cm_s":4,"res_mm":360},
         {"id":2,"x_mm":1250,"y_mm":3100,"speed_cm_s":0,"res_mm":360}]}
```

Coordinates, once calibrated (`radar_cal`): body coordinates, **+x = the robot's right**, **+y = ahead**,
origin under the head's yaw axis. Before that, the sensor's own coordinates with the build default
`RADAR_X_SIGN` (y = distance in front of the sensor, x lateral).

### `state`
Sent at ~1 Hz and right after `hello_ack`.

| Field | Meaning |
|---|---|
| `owner` | Current head owner: `AUTO_TRACK`, `MANUAL_GAZE`, `MANUAL_HEAD`, `GESTURE`, or `CALIBRATION` |
| `head` | Last commanded pose in the project convention |
| `torque` | Whether servo torque is on |
| `tracking` | `true` while following is on, `AUTO_TRACK` owns the head and the attention has a person |
| `attention` | The radar attention: `enabled` (the `track` setting), `state` (`no_target`, `acquired`, `following`, `temporarily_lost`, `reacquiring`, `released`), `tracks`, `ghosts` (learned reflection spots), `face_rise_mm`, and while it has a place to look at: `track`, `x_mm`, `y_mm`, `vx_mm_s`, `vy_mm_s`, `yaw_deg`, `pitch_deg` |
| `speaking` | Stays `false` until Milestone 4 |
| `idle` | The face's idle state: `awake`, `drowsy` (no interaction for 5 min), `asleep` (15 min), `waking` |
| `radar_cal` | The radar calibration in use: `calibrated`, `x_sign`, `aim_deg`, `offset_x_mm`, `offset_y_mm`, `height_mm` (see `radar_cal`) |
| `eye_contact` | Eye contact (since 2026-12-06): `active` (a face is steering), `yaw`, `pitch` (the correction added to the radar direction) |
| `privacy` | The body's privacy as the Pi told the head on this session (since 2026-12-06); left out until it has |
| `power` | The head's power, read every 5 s (since 2026-12-06): `usb_mv` (the CoreS3's USB-C input), `battery_mv`, `battery_pct`, `charging` (its own battery), `base_mv`, `base_ma` (the StackChan base's INA226; current positive while the battery discharges); a value not known is left out |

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

## Pi → head (StackChan)

### `hello_ack`
Sent to every device. Echoes the accepted `role`.

```json
{"v":1,"type":"hello_ack","seq":1,"t_ms":12,"accepted":true,"proto":1,"role":"head","server":"pi-companion","server_version":"0.1.0"}
```

Not accepted: `error` is `protocol_mismatch`, `unknown_role`, or (M1.4) `pairing` (with `ca`, the robot CA as base64
DER; the connection stays open until Accept or Reject on the panel), `pairing_refused`, `not_paired`, `use_tls`.

### `look`: gaze / attention target
A **direction of attention**, normalized. It is **not** a servo angle.
- `x`: −1 = far left … +1 = far right (robot's frame).
- `y`: −1 = down … +1 = up. Since 2026-12-06 +1 is the head's full tilt up (84°, straight up; 90° before 2026-12-07) and −1 looks 20° down (the
  eyes; the head stops at level).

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

## Device-to-device: radar link (UDP, not the Pi)

When the LD2450 is wired to the body display, the body forwards its frames straight to the head, so the reflex
loop never goes through the Pi. Binary UDP on the LAN, implemented in
[`shared/firmware/RadarLink`](shared/firmware/RadarLink) and tested by `pio test -d stackchan-firmware -e native -f test_radar_link`.

| Datagram | Direction | Layout | When |
|---|---|---|---|
| subscribe | head → body, **subnet broadcast** to UDP 8766 | `"LDSB"` · port u16 LE · id length u8 · device id (≤ 23 bytes) | every 2 s while the head has Wi-Fi |
| frame | body → head, **unicast** to the subscribed port (8767) | `"LD24"` · sequence u32 LE · the 30-byte LD2450 frame, unchanged | every valid radar frame (~11 Hz), while a subscribe is less than 6 s old |

- The body sends only to the head that subscribed last, and stops 6 s after the last subscribe (head gone).
- The head checks the tag, the size and the LD2450 header/footer, then feeds the frame to the same parser it
  uses for a radar on its own UART. Sequence numbers give lost and late counts (late datagrams are dropped;
  a jump back of more than 16 means the body restarted).
- Without a body display nobody answers the subscribe, and the head uses its UART. If both deliver, the
  head's own UART wins.
- Nothing here is authenticated: it is LAN-only, like the rest of the system. A forged frame could at most
  move the head's gaze.

## Pi → every device

### `emotion`
Semantic emotion, **broadcast** to every connected device without a `request_id`. Each device renders it
itself: the body animates arms, heart and colour; the head shows it on its face. It is never
pixels or servo angles.
- `name`: `neutral`, `happy`, `sad`, `surprised`, `curious`, `thinking`, `sleepy`, `excited`, `angry`.
  `angry` at intensity ≥ 0.85 also plays the `tantrum` gesture, and `thinking` the `thinking` gesture, on each device (both receive the same
  broadcast, so they act together without the Pi coordinating them).
- `intensity`: 0…1 (default 0.7).
- Optional `valence` (−1…1) and `arousal` (0…1) for the continuous ExpressionMixer (M3).

```json
{"v":1,"type":"emotion","seq":51,"t_ms":90112,"name":"happy","intensity":0.8}
```

### `gesture`
An expressive movement, **broadcast** to every device; each plays its own part. Acked when a `request_id`
is present: `ok:false, error:"busy"` when the head cannot play it now (self-test, another gesture, OTA),
`invalid_fields` for an unknown name.
- `name`: `tantrum`: the head shakes "no, no, no" a few times, then looks all the way up at the ceiling
  with its eyes rolled up (the only time it goes past the everyday pitch limit), then returns to where it
  was; the body's arms jerk up and its heart flashes red.
- `name`: `thinking`: the head turns about 15° toward where the thinking eyes look (up and to the robot's
  left), lingers ~4 s, then comes back; within the everyday limits. The body keeps its thinking pose.
  `emotion thinking` plays it too.
- `name`: `nod`: three calm dips of the head ("yes", ~2 s; 12° at full intensity). `shake`: a calm turn
  to each side, twice, fading ("no", ~2 s; 14°). Within the everyday limits. The body (since 2026-12-11) dips
  both forearms twice with a `nod`, and turns its palms out and swings its forearms side to side with a `shake`.
- `name` (2026-12-07, M7): `tilt`: a slow small turn to one side and up, held ("hm?"; the head has no roll
  axis; 12° / 7° at full intensity; sides alternate); `emotion curious` from 0.4 plays it too. `recoil`: a quick
  pull back and up (14°), held a moment, a calm return; `emotion surprised` from 0.4 plays it too (also a
  poke that wakes it). `lean_in`: a slow dip toward the person (10°), held ~2.4 s, slowly back. `look_away`:
  the eyes, then the head look aside and a little up (16°), then back to the person; the head also plays it
  (at 0.5) at the first phrase of about every second answer (`speech`). All within the everyday limits.
  The body plays its part of `tilt` (a hand raised, "hm?"), `recoil` (the arms jerk up toward the chest, a
  small dip) and `lean_in` (the forearms together in front, held); since 2026-12-11 the Pi sends these three
  to the body too. `look_away` goes to the head alone (a body built before 2026-12-07 acks the newer names
  `invalid_fields`).
- A gesture that only fills time (the thinking turn, a speech beat, the look aside at the start of speech)
  gives way to any other gesture; otherwise a gesture arriving mid-gesture is refused (`busy`).
- `intensity`: 0…1 (default 1.0 from the Pi): the size of the movements.
- A head command arriving mid-gesture cancels it; the head returns to the start pose first.

```json
{"v":1,"type":"gesture","seq":54,"t_ms":91500,"request_id":"pi-19","name":"tantrum","intensity":1.0}
```

## Pi → head

### `face_style`
How the face looks. Sent to the head (acked) and, when it carries `face`, `background` or `reset`, also to
the body: its hands, neck (and legs under a skirt or dress) follow the skin colour (a very dark colour keeps
its light-grey robot hands), and its screen background follows `background`. Every field is
optional; only the ones present change, each device keeps the rest and saves it across restarts. `reset: true`
returns to the default look first. Anything malformed gets `invalid_fields` and nothing is applied.
- Colours `"#RRGGBB"`: `face` (the skin; the whole screen with shape `full`), `background` (around a shaped
  face), `eyes`, `pupils`, `features` (brows, nose, mouth), `hair_color`, `lips` (the mouth in its own
  colour, drawn a little fuller).
- `shape`: `full`, `oval`, `round`, `square`, `helmet` (a robot head between Eilik and the movie *Robots*:
  a rounded shell in `shell`, a stripe on top and ear bolts in `accent`, a visor in `face` in which the eyes
  and the mouth glow, kept inside it for every emotion; brows sit on the shell). `hair`: `none`, `short`, `bangs`, `long`, `bun` (two buns),
  `spiky`. `nose`: `none`, `button`, `dot`, `triangle`, `round`, `natural` (shaded in the face's own skin tones: a darker
  underside and nostrils, a highlight on the tip, a soft shadow down the bridge; on a very dark face a crescent in
  the features colour; 2026-12-12) (`true`/`false` = button/none).
- `nose_size`: 50…250, the nose's size in % of the standard nose, for every shape (default 100; 2026-12-12).
- `brows`, `lashes` (three strokes at each eye's outer corner): `true`/`false`.
- `width`, `height`: 60…100 each, the face's width and height in % (a robot's wide, flat face, a person's
  taller one); `size` sets both at once.
- `size`: 60…100, the face's size on the head's screen in %, anchored at the bottom edge, where the body's
  neck is (default 95). Below 100 a full-screen face becomes a rounded face on the background, and the hair
  moves down with the face.

Console: `face color|background|eyes|pupils|features|hair-color|lips #RRGGBB`, `face shape|hair|nose NAME`,
`face brows|lashes on|off`, `face reset`. The control panel has pickers and presets; voice will send the same message.

```json
{"v":1,"type":"face_style","seq":60,"t_ms":95000,"request_id":"pi-21","face":"#F2C9A0","background":"#1B2433",
 "shape":"oval","hair":"long","hair_color":"#3A2A20","nose":"triangle","brows":true}
```

### `face`
Eye contact (M9 slice 2, 2026-12-06): a face the Pi found in a frame of the head's live view. Not acked, a few a
second while the Pi looks (eye contact on, privacy off, someone near, the head following people). `seen: false`:
no face in the latest frame. Otherwise:
- `x`, `y`: the face centre, −1…1 from the image centre (`x` to the image's right, `y` down); `size`: its width
  as a share of the image; `score`: 0…1;
- `yaw`, `pitch`, `ms`: the stamp the head put on that frame (each part of `GET /api/camera.mjpg` carries the
  header `X-Head: <yaw>,<pitch>,<ms>`: the commanded pose and the head's clock when it was taken). The head places
  the face relative to where it pointed then, not where it points when the message arrives.

The head adds a correction to the radar direction while a fresh face (≤ 1 s) lies within 15° of the radar
target: limited to 10°, smoothed, fading out when no face comes. `state` reports it as `eye_contact`
(`active`, `yaw`, `pitch`).

```json
{"v":1,"type":"face","seq":91,"t_ms":120400,"seen":true,"x":0.21,"y":-0.12,"size":0.28,"score":0.93,"yaw":6.4,"pitch":3.1,"ms":845210}
```

### `track`
Whether the head follows people. With `enabled: true` and `AUTO_TRACK` owning the head, the attention picks
the nearest person from the radar (coasting through dropouts, ignoring steady reflections) and the gaze model
moves the eyes at once and the head after them. Off by default, so the head stays still after power-on.
- `enabled`: `true`/`false`.
- `face_rise_mm`: −1000…1000, how far above the robot's eyes people's faces are (negative = below). The head
  tilts up accordingly, more for someone close; it cannot tilt below level, so the eyes look down instead.

Acked; both fields optional, saved across restarts. `look`, `head` and gestures still take the head as
before; `auto` hands it back. The head announces the capability `attention` and reports `state.attention`.
Console: `track on|off`, `track faces above|level|below|CM`, `track`.

```json
{"v":1,"type":"track","seq":80,"t_ms":120000,"request_id":"pi-40","enabled":true,"face_rise_mm":350}
```

### `still`
Hold still (2026-12-07, user: "add a button to inhibit all head motion"). With `on: true` the head stops where
it is and refuses every movement: following people, eye contact, gestures (also those of emotions and of
speech), `head` and the self-test are acked `ok: false, error: "holding_still"`; `look` and `auto` still change
where the eyes look and who owns the head, without moving it. The eyes and the face stay alive. `on: false`
lets it move again (smoothly on from where it stopped). Acked; saved across restarts: held at a restart, the
head skips the homing and stays limp where it rests until released. The head reports `state.still`.
Console: `still on|off`; panel: *Head still* in the menu's quick controls; body: *Head still* in its menu;
by voice: "hold still" / "you can move again".

```json
{"v":1,"type":"still","seq":81,"t_ms":121000,"request_id":"pi-41","on":true}
```

### `radar_cal`
Where the radar sits relative to the head, so that every target can be turned into body coordinates
(+x = the robot's right, +y = ahead, origin under the head's yaw axis):

    body = R(aim_deg) · (x_sign · x, y) + (offset_x_mm, offset_y_mm)

Acked. Every field is optional; only the ones present change; the head saves them across restarts.
`reset: true` goes back to the build defaults (`RADAR_X_SIGN`, no aim or offset) and "not calibrated".
Anything out of range gets `invalid_fields` and nothing is applied. The head reports the values in use in
`state.radar_cal` and announces the capability `radar_cal` in `hello`.
- `x_sign`: `1` or `-1` (the sensor's x points to the robot's left).
- `aim_deg`: −45…45; + = the radar is turned toward the robot's left.
- `offset_x_mm`, `offset_y_mm`: −2000…2000; the radar's position seen from the head (+x right, +y in front).
- `height_mm`: −2000…2000; the radar below the head's eyes (+). Stored for pitch in Milestone 2.

The Pi measures the values with a guided routine (UsersManual, "Calibrating the radar") and can also send
typed values (`radar cal set …`).

```json
{"v":1,"type":"radar_cal","seq":70,"t_ms":98000,"request_id":"pi-30","x_sign":-1,"aim_deg":8.5,
 "offset_x_mm":-140,"offset_y_mm":35,"height_mm":110}
```

### `speech`
Pi → head and body (the head since 2026-12-04, M5 slice E; the body since 2026-12-11): the robot speaks. `state`: `start` (the first sentence starts playing),
`phrase` (the next sentence starts), `stop` (the speech ended or was stopped). Timed by the Pi to the body's
playback, like `mouth`; not acked. At a new phrase the head now and then makes a small beat (a slight dip or turn of
a few degrees, at most every 2.5 s, back to where it was) and blinks; between them it blinks less; while it speaks
its eyes look at the person the radar sees, also with following off. With no `stop` for 20 s it counts as quiet.
On the body, `start` and `phrase` make a small hand gesture now and then (talking hands: about 60 % of phrases,
one forearm or both lifting and back in ~0.6 s, scaled by the mood, none while sleepy); a body built before
2026-12-11 ignores the message.

```json
{"v":1,"type":"speech","seq":82,"t_ms":120100,"state":"phrase"}
```

### `mouth`
Lip-sync while the robot speaks (Milestone 4, level 1 of M5's lip-sync). How far the head's mouth is
open, `open` 0..1, from the loudness of the speech the body plays at that moment. The Pi sends about 25 a
second, each timed to the body's playback, only when the level changes, and `0` when the speech ends or
is stopped. Not acked. The head opens the mouth fast, closes it a little slower, rounds it and relaxes
the smile while it is open, and closes it by itself 200 ms after the last one.

```json
{"v":1,"type":"mouth","seq":81,"t_ms":120040,"open":0.62}
```

## Pi → body

### `body_style`
The body figure and its clothes. Acked; every field optional, only the ones present change, saved in the
body's NVS. `reset: true` returns to the default look first. Anything malformed gets `invalid_fields`.
- `figure`: `neutral`, `masculine` (broad waist, narrow hips), `feminine` (narrow waist, wider hips), `robot`
  (a machine: boxy plating in the `top` colour, a chest panel with the heart as its core, blinking status lights at the waist, joints, legs with
  knee joints and grippers in the `bottom` colour, block feet; the outfit and the skin colour don't apply),
  `modern` (a companion bot: a glossy egg in the `top` colour on a round base, a collar and paddle arms in
  the `bottom` colour as the accent, the heart as a small light; it doesn't breathe).
- `outfit`: `pants`, `skirt` (legs in skin colour below the hem), `dress` (top and skirt in the `top` colour).
- `shirt` (2026-12-14): the top worn with pants or a skirt: `plain` (default), `longsleeve` and `shortsleeve`
  (buttoned, with a collar), `tie` (a long-sleeve shirt with a tie in a colour chosen to go with `top`),
  `turtleneck` (a sweater with a rolled collar), `tshirt` (a round neckline, short sleeves). A dress and the
  robots have none. Part of the look (a `reset` returns to `plain`).
- `top`, `bottom`: colours `"#RRGGBB"` (shirt; pants or skirt).
- `scale`: 70…110, the figure's size in % around its neck, which stays under the real head (default 95).
  Above 100 only the width grows (the legs must stay above the status bar).
- `shift`: 0…40, landscape only: how many mm left of the place where a horizontal left arm just fits the body
  sits, so its neck is under the real head (default 26). The body's own setting, saved apart from the look
  (a `reset` keeps it) and reported as `body_state.shift`; the torso never leaves the screen.
- `torso_length`, `torso_width`, `leg_length` (80…120), `leg_width` (70…130), `hip_width` (80…130): the figure's
  proportions in % of the standard shape (default 100; 2026-12-12, the panel's sliders). The torso's and the legs'
  lengths add (the feet may reach down behind a caption, which is drawn over them); only the status bar (portrait:
  the card) stops them, where the legs give way and the torso keeps its length. The neck stays put; the arms
  keep their width; `hip_width` multiplies the figure's own hips, never narrower than its waist. The body's own
  settings like `shift` (a `reset` keeps them), saved on the body and reported in `body_state` under the same names.

- `heart` (2026-12-14): `true` (default) or `false`, the beating heart on the chest (the robots' light too)
  shown or hidden. The body's own setting like `shift` (a `reset` keeps it), reported as `body_state.heart`.

Console: `body figure|outfit|shirt NAME`, `body heart on|off`, `body top|bottom #RRGGBB`, `body look reset`. The control panel has
selectors and combined face + body looks.

```json
{"v":1,"type":"body_style","seq":61,"t_ms":95500,"request_id":"pi-22","figure":"feminine","outfit":"skirt",
 "top":"#FFFFFF","bottom":"#2F6BD8"}
```

### `display_show`
Show an information card; the body returns to its animation when the card is cleared or expires. Acked.
- `card`: kind. `text` (information), `prompt` (a question with buttons) or `image` (a card the Pi drew);
  `weather` and `diagram` are reserved. An unknown kind is refused with `ok:false, error:"unsupported_card"`.
- `prompt` only: `actions`, 1–3 buttons `{"id": "[a-z0-9_]{1,23}", "label": "≤ 24 bytes"}` (a missing label
  shows the id), and `id` is required. The body shows a prompt full screen with the buttons along the
  bottom; a tap sends `card_action`. `actions` on a text card is `invalid_fields`.
- `id` (optional, ≤ 23 characters), `title` (optional, ≤ 48 bytes), `text` (≤ 480 bytes UTF-8).
- `ttl_s`: seconds until the card expires; `0` = until cleared or replaced (maximum 3600).
- `radar` (optional, boolean): show the body's own live radar plot (raw sensor view) on one half of the
  screen and the card on the other. The radar calibration uses it; its marks arrive as `radar_view`.
- `image` only: `path` (required, `/card/` and an 8–40 character token of `[A-Za-z0-9_-]`) and `full`
  (optional, boolean: full screen instead of beside the figure, or below it in portrait). The body fetches
  `http://<pi>:<port><path>?w=W&h=H` on the device port at the size of its card area (377×532 beside the figure,
  568×351 below it, 992×532 or 568×956 full screen) and expects exactly W×H×2 bytes of RGB565, little-endian,
  rows top down; anything else is not shown. Until it arrives the card shows `title` and "Loading...", and
  says so if it fails. `text` is optional; `actions` and `radar` are `invalid_fields`. Images never travel
  inline (frame limit). The Pi answers `404` for an unknown or expired token (an hour), so nothing but its
  own cards can be fetched.

```json
{"v":1,"type":"display_show","seq":52,"t_ms":90500,"request_id":"pi-17","card":"text","id":"hello",
 "title":"Hello","text":"Nice to see you again!","ttl_s":30}
{"v":1,"type":"display_show","seq":71,"t_ms":98500,"card":"prompt","id":"radar-cal","radar":true,
 "title":"Radar calibration - walk 1/2","text":"Now walk slowly along the line to the other end, then stand still.",
 "actions":[{"id":"cancel","label":"Cancel"}]}
{"v":1,"type":"display_show","seq":66,"t_ms":77000,"request_id":"pi-31","card":"image","id":"weather",
 "path":"/card/Xk3vQ9mT2pLa","title":"Weather","ttl_s":60,"full":false}
```

### `radar_view`
Marks over the live radar plot of a `radar` card: what the Pi makes of the radar during the calibration.
All in raw sensor coordinates (mm, `x` lateral, `y` ahead, `0 <= y <= 8000`, `|x| <= 8000`). Each field
is optional and each message replaces every mark, so a field left out is cleared. Sent about twice a
second while the Pi records a walk; not acked. The marks go when the card goes.
- `path`: up to 24 points `[x, y]`, the person's path so far, oldest first.
- `you`: `[x, y]`, where the Pi thinks the person is now.
- `line`: two points, the line fitted to the last walk, from its start to its end.

```json
{"v":1,"type":"radar_view","seq":40,"t_ms":52000,"path":[[-650,1010],[-420,1004],[-150,995],[90,1002]],
 "you":[90,1002],"line":[[-700,1012],[690,991]]}
```

### `display_clear`
Remove the current card, or only the card with this `id`. Acked with `ok:true` even when there was no
matching card (clearing is idempotent).

```json
{"v":1,"type":"display_clear","seq":53,"t_ms":91000,"request_id":"pi-18"}
```

### `status_bar`
Pi → body, acked: what the body's status bar shows and/or the local time zone. Both are saved on the body.
- `layout` (optional): `full` (Wi-Fi, network name, address, Claude cost, Pi, round trip,
  fps; the default), `standard` (Wi-Fi, Claude cost, Pi, round trip, fps), `simple` (Wi-Fi, Claude cost,
  Pi), `clock` (the time, Wi-Fi, Claude cost, Pi), `network` (Wi-Fi, network name, address, signal, Pi,
  round trip), `minimal` (nothing more). Also chosen in the body's menu; reported in `body_state.status_bar`.
  The voice input mode beside the Talk button, and Privacy when on, are shown in every layout.
- `tz` (optional): the local time zone as a POSIX TZ string (≤ 47 characters: letters, digits, `+-,./:<>`),
  for the clock. The Pi sends its own (the last line of `/etc/localtime`) whenever the body connects.
- At least one of the two; anything else is refused with `invalid_fields`.

```json
{"v":1,"type":"status_bar","seq":65,"t_ms":76000,"request_id":"pi-30","layout":"clock","tz":"CET-1CEST,M3.5.0,M10.5.0/3"}
```

### `cost`
Pi → body, not acked: what Claude has cost, for the body's status bar ("Claude $18.40" left of the Pi status).
Sent on change and every 10 s; the body hides it 30 s after the last one.
- `text`: at most 15 bytes UTF-8 (longer is refused): the credit left as the Pi counts it, or today's
  spending ("$0.42 today") when no credit is entered; empty hides it (the panel's *never*, or *only when low*
  while all is well).
- `level` (optional): `ok` (default, plain), `near` (amber: credit low or 80 % of a budget), `over` (red: a
  budget or the credit used up).

```json
{"v":1,"type":"cost","seq":64,"t_ms":75000,"text":"$18.40","level":"near"}
```

### `caption`
Pi → body, not acked: a caption under the body figure (switched on and off in the panel, `body captions on|off`).
- `text` (≤ 200 bytes; longer is refused, the Pi cuts at a word with "..."): empty clears it.
- `who` (optional): `robot` (what it says, white; default) or `you` (what it heard, blue, shown as "You: ...").
- `ttl_s` (optional, 1..60, default 8): how long it stays. Hidden under a full-screen card.
- `style` (optional): `plain` (a dark strip; default) or `comic` (a speech bubble pointing at the robot for
  `robot`, a pale yellow narration box for `you`). Centred under the figure, as wide as the text needs.

```json
{"v":1,"type":"caption","seq":63,"t_ms":74000,"text":"It is 4:05 pm.","who":"robot","ttl_s":4,"style":"comic"}
```

### `listen_state`
What the Pi's listening service is doing, for the body's status bar. Sent when it changes and every few
seconds (so a body that just connected catches up). Not acked.
- `state`: `idle` (not listening), `waiting` (for the wake phrase, or for a sentence in mode `always`),
  `listening` (hearing a sentence), `thinking` (turning it into text).
- `mode`: `tap` (the Talk key), `wake` (the wake phrase), `always`.
- `phrase` (optional, ≤ 24 bytes): the wake phrase in mode `wake`.
- `small_talk` (optional, bool): Claude's small talk, for the body's menu switch.
- `follow` (optional, bool, 2026-12-07): whether the head follows people (`track`), for the body's menu switch;
  absent while no head is connected (the switch is then disabled).
- `still` (optional, bool, 2026-12-07): whether the head holds still (`still`), for the body's menu button; absent
  while no head is connected.
- `muted` (optional, bool, since 2026-12-04): the body's speaker mute; the head shows a crossed-out speaker
  in its top right corner while it is on.

```json
{"v":1,"type":"listen_state","seq":60,"t_ms":71000,"state":"waiting","mode":"wake","phrase":"hey jarvis"}
```

### `camera_key`
Pi → body, Pi → head (acked; the head since 2026-12-06): the key the camera routes require (the HTTP header `X-Camera-Key`, see "The body camera
over HTTP"). 32 lowercase hex digits. The Pi makes it once (`state/secrets.json`, mode 600) and sends it on every
body and every head session (both get the same key, only over the TLS link); the device saves it (NVS) and reports
only `camera_locked` in `/api/status`. Nobody logs it. The head's routes are `GET /api/camera.jpg` (640 × 480) and
`GET /api/camera.mjpg` (320 × 240, about 2 frames a second); its cap `camera_gc0308`.

The key also opens `GET /api/screen.raw` on both devices (2026-12-13, the panel's combined screenshot): the
screen as it is, a 12-byte header then RGB565 pixels. Header: `JFGS`, width and height (u16 little-endian),
the format (u8: 0 = RGB565 big-endian, the head; 1 = little-endian, the body), the quarter turns clockwise
that show it upright (u8), the head's x (u16 little-endian: on the body, where the head sits above the top
edge of the upright picture, the neck's middle; 0 = none, as from the head). The head composes its 320 × 240 from the face it last drew (409
while its status screen is up); the body copies its 1024 × 600 frame buffer. 401 without the key, 404 on
older firmware.

```json
{"v":1,"type":"camera_key","seq":3,"t_ms":1200,"request_id":"pi-2","key":"0123456789abcdef0123456789abcdef"}
```

### Pairing and the TLS link (M1.4)

Paired devices connect to `wss://<pi>:<port + 1><path>` (the TLS port, 8766) with their own certificate from the
robot CA as the client certificate, and check the Pi's certificate against the CA they pinned (name
`pi-companion.local`). Only these sessions are trusted: `camera_key` and `auth_config` go nowhere else, and the
devices refuse them (`not_tls`) on a plain link. The plain port (8765) takes pairing from anywhere, sessions only
from the Pi itself (the simulators) or, with `stackchan.allow_plain`, from older firmware; `/card/` and `/audio`
then need the TLS port too.

1. An unpaired device connects to the plain port; its `hello` carries `name` and `csr`.
2. The Pi answers `hello_ack {accepted:false, error:"pairing", ca}` and shows the request on the panel. Both sides
   show the code: the first 4 bytes of SHA-256(`"jfg-pair"` + the device's public key (SubjectPublicKeyInfo DER)
   + the CA's DER), big-endian, mod 1 000 000, as `ddd ddd`.
3. After *Accept* the Pi sends `cert` and closes the connection. The device checks that the certificate fits its
   key and that CA, saves both, and reconnects over TLS.

### `cert`
Pi → device: the device's certificate (base64 DER; ~700 characters). After pairing (not acked: the Pi closes the
connection), or on a trusted session when the device's address is not in it or it ends within 30 days (acked).

```json
{"v":1,"type":"cert","seq":4,"t_ms":1300,"request_id":"pi-3","kind":"device","der":"MIIBxzCCAW2gAwIBAgIU…"}
```

### `auth_config`
Pi → paired device (acked, trusted sessions only, never logged): the one login of the three web pages. `gen` and
`key` (hex) sign the tokens; `salt`, `rounds` and `hash` are the PBKDF2-SHA256 hash of the password; `peers` are the
three pages' addresses (the links between them, and the only places a login ticket may go); `now` is the Pi's clock
for a device without one. Sent on every session, after a password change and after *Log out everywhere*.

```json
{"v":1,"type":"auth_config","seq":5,"t_ms":1400,"request_id":"pi-4","gen":1,"key":"0001…1e1f",
 "salt":"0001…0e0f","rounds":10000,"hash":"e515…e8bf",
 "peers":{"panel":"https://<pi>:8443","head":"https://<head>","body":"https://<body>"},"now":1800000000}
```

Tokens (the same on the Pi, `web/auth.py`, and the devices, `shared/firmware/WebAuth`): session cookie
`jfg_session=s1.<gen>.<expiry>.<nonce>.<mac>`, ticket `t1.<gen>.<expiry>.<nonce>.<host>.<mac>`; `mac` = the first 16
bytes (hex) of HMAC-SHA256(`key`, everything before the last dot). A ticket is valid for 60 s, once, and only at the
`host` it names (the browser's `Host` header). Web routes: `/login` (GET the page, POST `{"password"}` on the devices;
the panel takes it over its `/auth` WebSocket), `/logout`, `/sso/ping`, `/sso/peers`, `/sso/accept?t=&next=`,
`/sso/go?to=<role>&next=`, `/sso/check?back=<role>&tried=&next=`.

### `top_touch`
Pi → head: the sensitivity of the touch sensor on top of the head (the tap that starts listening).
`sensitivity` 1..16, 16 the most sensitive (1–8 the sensor's low range, 9–16 its high range, each at levels 0–7).
The head saves it, acks, and reports it in `state` as `top_touch`. Default 13.

```json
{"v":1,"type":"top_touch","seq":61,"t_ms":72000,"request_id":"pi-19","sensitivity":14}
```

## Body → Pi

### `body_state`
Sent at ~1 Hz and right after `hello_ack`.

| Field | Meaning |
|---|---|
| `screen` | `body` (animation), `card` (information card) or `setup` (Wi-Fi setup portal) |
| `emotion` | Emotion currently shown |
| `card_id` | Id of the card on screen, if it has one |
| `figure`, `scale` | The body's figure and figure size (`body_style`); the Pi remembers face and body sizes per figure |
| `privacy` | Privacy mode (Key 2); also reported as an event, see `privacy` |
| `volume`, `muted` | Speaker volume 0–100 and the body's speaker mute. The volume is shared: the last change wins, whether it came from the Pi (audio link `volume`) or the body's menu. The mute is the body's own switch; while on, speech still arrives and is dropped. Left out when the body has no speaker |
| `status_bar` | What the status bar shows (`status_bar` layout), chosen on the panel or in the body's menu |
| `fps`, `free_heap`, `free_psram`, `uptime_ms` | Rendering and memory health |
| `net`, `wifi_rssi`, `ip` | `wifi`, `eth` or `ap` (own setup network) |
| `touches` | Touch events since boot |
| `link` | `ws_connects`, `rtt_ms`, `tx_dropped`, `rx_dropped`, as in the head's `diag` |

```json
{"v":1,"type":"body_state","seq":12,"t_ms":15010,"screen":"body","emotion":"neutral","privacy":false,
 "volume":70,"muted":false,"fps":58.5,"free_heap":245120,"free_psram":30112000,"uptime_ms":15010,"net":"wifi","wifi_rssi":-48,
 "ip":"192.0.2.47","touches":3,"link":{"ws_connects":1,"rtt_ms":6.2,"tx_dropped":0,"rx_dropped":0}}
```

### `touch`
A touch on the body display, rate-limited to 5 per second. `gesture`: `tap`, `long_press`, `swipe_left`,
`swipe_right`. `region`: `heart`, `torso`, `arm_left`, `arm_right`, `card`, `none`. `x`/`y` in display pixels.

The head sends `touch` too: a poke on its screen is `{"gesture":"tap","region":"face"}` (x/y in its
screen's pixels). A poke on either screen while the robot is sleepy (the `sleepy` emotion, or the head's
`idle` is `drowsy`/`asleep`) wakes it: the device poked looks surprised at once by itself, and the Pi sends
both `emotion` `surprised`, then `neutral` about 2 s later.

```json
{"v":1,"type":"touch","seq":13,"t_ms":15800,"gesture":"tap","region":"heart","x":512,"y":330}
```

### `button`
A keycap event. `key`: `talk` (Key 1) or `privacy` (Key 2). `action`: `click` or `long_press`.
A long press on `talk` restarts the body locally (the escape hatch, handled in the keycap driver so it
works even when the app hangs). It is **not** sent: the Pi just sees the body disconnect and reconnect.
`privacy` long presses are sent.
The head sends `button` too: a tap on the touch sensor on top of its head is `{"key":"talk","action":"click"}`
(capability `touch_top`), so the Pi listens as after the body's Talk key.

```json
{"v":1,"type":"button","seq":14,"t_ms":16100,"key":"talk","action":"click"}
```

### `privacy`
The privacy mode changed. **The body owns the switch** and its red LED shows it locally, even with the Pi
offline. While `on` is true the Pi must not use the microphone or the camera (enforced from Milestone 4).

```json
{"v":1,"type":"privacy","seq":15,"t_ms":17250,"on":true}
```

The Pi may also send `privacy` to the body (acked) to switch it **on**, for the voice command "privacy on".
The body refuses `on: false` (`only_on`): only its red key switches privacy off.

```json
{"v":1,"type":"privacy","seq":62,"t_ms":73000,"request_id":"pi-20","on":true}
```

**Pi → head** (acked, since 2026-12-06): the body's privacy state, which the head follows: `on` true or false. The
Pi sends it on every head session and on every change (and `on: true` while the body's state is not known). The
head closes its camera and shows a crossed-out eye while it is on, keeps the camera closed until it has heard the
state on the current session, and reports it in `state` as `privacy`.

### `card_action`
A button on a prompt card was tapped: `card_id` is the prompt's `id`, `action` the button's id. Not acked;
the Pi answers with its next card. The body's own full-screen menu (≡ Menu, or a long press on the status bar)
uses it for its calibration buttons, with `card_id: "body-menu"`: `action: "radar_cal_start_100"` starts the
radar calibration with the line 100 cm away (`radar_cal_start` alone = the Pi's default, 1 m); `small_talk_on` /
`small_talk_off`; `follow_on` / `follow_off` (2026-12-07: the head follows people or not); `still_on` / `still_off` (2026-12-07: hold the head still); and (since 2026-12-04) `camera_what` / `camera_scan`, the body camera's buttons. Everything else
in the menu (volume, mute, privacy, brightness, Close) stays on the body.

**The body camera over HTTP** (not this link). **Every camera route needs the header `X-Camera-Key`** (the key from
`camera_key`, since 2026-12-05); without it, or before the Pi has sent one, the answer is 401. Since M1.4 over HTTPS
(`https://<body>/`, the robot CA) for a paired body; the camera routes take the key, not the login. `GET https://<body>/api/camera.jpg` takes a picture (~1 s) and
returns it as a 1280×720 JPEG; `?aim=N` (0–5) shows the viewfinder on the body for N seconds first (a tap there
takes it at once). 403 while privacy is on, 503 without a camera or while it is busy. `GET /api/camera.mjpg` is the
live view: `multipart/x-mixed-replace` JPEGs (640×360, ~8 a second; chunked, each part with its `Content-Length`), at
most two clients, 5 minutes, ending with privacy. Only the Pi uses it: it relays one stream to every viewer of the
panel's live view over the panel's WebSocket (`camera_live` on/off, the JPEGs as binary messages; `camera_live.py`). `GET /api/camera/size?set=1920x1080` sets the photo resolution (one of `camera_sizes`; saved on the body, applied when
the camera next starts). The body's `/api/status` says `camera` (the sensor, or `none`), `captures`, `camera_mode`
(`idle`/`aim`/`photo`/`live`), `live_clients`, `camera_sizes`, `camera_size` and `camera_locked` (a key is set). The Pi fetches a picture only on an explicit
request (voice, a button).

```json
{"v":1,"type":"card_action","seq":41,"t_ms":52000,"card_id":"radar-cal","action":"go"}
```

## Both directions: `ping` / `pong`
The receiver answers `ping` with `pong`, echoing `request_id` and copying the ping's `t_ms` into `echo_t_ms`. The sender computes RTT on its own clock.
- The Pi pings every connected device every `ping_interval_s` (2 s).
- The StackChan pings every 2 s and shows the RTT on screen; the body does the same on its status overlay.

```json
{"v":1,"type":"ping","seq":48,"t_ms":64000,"request_id":"sc-12"}
{"v":1,"type":"pong","seq":20,"t_ms":40010,"request_id":"sc-12","echo_t_ms":64000}
```

## Audio link: body ↔ Pi (binary, Milestone 4)

A second WebSocket per body, beside the JSON control link, so bulk audio never delays control messages
and the 1 KB JSON limit stays: `ws://<pi-host>:8765/audio`. The body connects as soon as it has Wi-Fi
(reconnecting every 3 s), sends `hello` first, and the Pi closes a connection without one within 5 s
(code 1008). A new audio connection replaces the old one.

**Binary frames only**, each one message: an 8-byte header, then the payload.

| Bytes | Field | Value |
|---|---|---|
| 0–1 | magic | `AU` |
| 2 | version | 1 |
| 3 | kind | see below |
| 4–5 | seq | u16 little-endian, per sender, wraps |
| 6–7 | length | u16 LE, payload bytes (at most 2048); must match the frame |

| Kind | Direction | Payload |
|---|---|---|
| 1 `hello` | body → Pi | the body's `device_id` (UTF-8) |
| 2 `speaker_pcm` | Pi → body | PCM to play: 16 kHz, mono, 16-bit LE; normally 20 ms = 640 bytes, the last one shorter |
| 3 `mic_pcm` | body → Pi | captured PCM, same format (slice B; only while capturing **and** privacy is off). Since 2026-12-04 the body sends 60 ms (three 20 ms frames, 1920 bytes) per message and nothing while its speaker plays; the Pi splits any payload into 20 ms frames, so 20 ms messages still work |
| 4 `speaker_end` | Pi → body | none: the utterance is complete; play out what is buffered, then the amp goes off |
| 5 `speaker_stop` | Pi → body | none: stop at once and drop what is buffered |
| 6 `capture_start` / 7 `capture_stop` | Pi → body | none: start/stop sending `mic_pcm` (the body refuses while privacy is on) |
| 8 `volume` | Pi → body | 1 byte, 0–100; the body saves it |
| 9 `mic_ref` | body → Pi | diagnostics (slice F, 2026-12-04): during the echo test 20 ms of mic and echo reference interleaved (1280 bytes); during the barge-in trace, per 20 ms frame the raw-mic, cleaned-mic and reference levels as int16 tenths of a dB, 25 frames to a message |
| 10 `ref_test` | Pi → body | 1 byte: 1 = the echo test (`mic_ref` with audio, the codec's echo reference on), 2 = the barge-in trace (levels while it speaks), 0 = stop; the body stops by itself after 30 s |
| 11 `barge_in` | body → Pi | none: someone talks over the robot; the cleaned microphone (`mic_pcm`, the 600 ms before included) follows for up to 8 s or until `capture_stop`. The Pi stops the speech and listens |
| 12 `barge_mode` | Pi → body | 2 bytes: on (1/0) and the margin in dB (3–30; the threshold is −55 dBFS + margin after the echo canceller). Sent at every connect; the body does not save it |
| 13 `mute` | Pi → body | 1 byte: the speaker mute on (1) / off (0), as the body's own switch; the body saves it |
| 14 `volume_max` | Pi → body | 1 byte, 20…100 (2026-12-07): the speaker maximum, the codec's volume at volume 100; the volume spans the 40 dB below it. Saved on the body, reported as `body_state.volume_max` |

Malformed frames (wrong magic, version or length, an unknown kind, odd-sized PCM) are dropped. The Pi sends
the first 0.3 s at once, then twice real time until it is 1.5 s ahead, then real time (one big burst
overflowed the body's TCP receive queue); the body buffers up to 4 s in PSRAM and starts playing after
150 ms of audio (a gap plays as silence and counts as an underrun). Its console status shows `audio`:
connected, playing, capturing, volume, frames in, underruns.

## Reserved for later milestones (not implemented)

Drafts only. Their fields may change before they're implemented, and they'll get schemas then.

| Type | Direction | Milestone | Purpose (draft) |
|---|---|---|---|
| `emotion` extensions | Pi → all | 3 / 6 | More continuous parameters (`attention`, `confidence`, `curiosity`, `amusement`, …) for the ExpressionMixer |
| `gesture` names | Pi → head, body | 7 | Arm gestures on the body (small ones as offsets over the base pose); `tilt`, `recoil`, `lean_in`, `look_away` came 2026-12-07 |
| `display_show` cards | Pi → body | 6 / 11 | `weather` (now an `image` card the Pi draws), `diagram` |
| `mouth` visemes | Pi → SC | 5 | Mouth shapes per sound (level 2), on top of today's `mouth` level |
| raw radar mode | SC → Pi | later | Optional per-frame radar dump for diagnostics |

## Changing the protocol

1. Update the firmware (`shared/firmware/Protocol`, used by the head and the body), the Pi (`protocol.py`) and the simulators together.
2. Update or add the schema and an example in `shared/protocol/`.
3. Update this file and `CHANGELOG.md`.
4. Run `pio test -e native` and `pytest`. The schema tests catch drift between the implementations.
