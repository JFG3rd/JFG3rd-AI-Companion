# Roadmap

**Where we are (2026-12-08, evening):** M1, M1.1 (first part), M1.2, M1.3 and M1.4 built and in daily use;
M2 follows the nearest person (the ruler offsets still to do); M3 largely done; **M4 done**, and since
2026-12-07 speech-to-text runs on **whisper.cpp** with the encoder's window cut to the sentence: **0.2–0.8 s a
sentence** instead of ~3 s (step 7 below). **M5/M6 done in their first form** (Claude by voice with tools,
memory, cards, costs, the archive and the workspace; speaking while Claude writes; feelings and nods from the
answers; the follow-up window; interrupting by voice with echo cancellation on the body; speaking behaviour).
M7: the GestureEngine (nod, shake, tilt, recoil, lean in, look away). **M9 started:** the body camera (*What
is this?*, *Scan*, viewfinder, live view) and the head camera (*What do you see?*, live view, **eye contact**
from faces found on the Pi, its field of view measured at 52° × 33°). Since 2026-12-07 also: smooth head moves
and homing at start, the head on the strongest Wi-Fi access point (or a pinned one), a Logs page, *Follow
people* and *Head still* switches on the panel, the body and by voice, and a speaker maximum (full volume
without distortion). **Since 2026-12-08, M11 everyday functions:** the weather answered on the Pi with the
official warnings, air and pollen; timers, alarms and reminders (medication too).
**Next: the Pi swap (M12; the Hailo-8L for eye contact); the radar distances by voice (step 5); the M1.4
browser checks; the wake-phrase counts (step 1).**

**Up next, in order (planned 2026-12-01, evening; updated 2026-12-02):**
1. **A few days of daily use of listening** (small fixes only):
   - How often the trained "Hey Robot" misses your real voice (66 % of synthetic test voices) and how many
     triggers Whisper rejects: count both and show them on the *Listening* card; if it misses often, retrain
     with more weight on hearing the phrase (Whisper's check already filters the false triggers).
   - Head taps nobody made: none since all three zones are needed; keep watching.
   - The body's keycap flicker: try another power supply (5 V, ≥ 3 A); if it stays, look at the keycaps' 3V3.
2. ~~**M4 slice C, the robot answers**~~ done 2026-12-01: echo and simple answers in the language it heard;
   curious face while listening, thinking face while Whisper works; a Talk tap stops it talking and listens;
   replies and timings on the panel. Still open: "stop" by voice while it speaks (needs echo cancellation).
3. ~~**Voice commands**~~ done 2026-12-01: stop, privacy on, follow me / look at me, stop following, louder,
   quieter, calibrate the radar, help; the calibration asks aloud and listens for start / save / again /
   cancel, and says the result.
   Also done 2026-12-01: **captions** under the body of what the robot says and what it heard, centred under
   the body, plain or as a comic speech bubble (switch and style on the panel's *Body Display* card).
   Daily use: check the caption size and the bubble's tail, and whether "you" captions are wanted.
4. **M5 + M6 together, the robot talks with Claude** (user, 2026-12-02: built together, since speaking well
   and answering well need each other; the radar calibration is perfected later). Decided: **Claude Opus 5.5**
   (`CLAUDE_MODEL`, low effort so it starts quickly); a **follow-up window** (~6 s of listening after each
   answer, no wake phrase needed); **echo cancellation on the Pi** for barge-in by voice. Slices:
   - **A. Claude answers** (M6 core; done 2026-12-02, Pi tests 245, answers on the unit): `llm/claude.py`, an async streaming client (model from the config;
     timeout, retry, cancel). **The API key is entered on the panel** (user, 2026-12-02: easy setup for other
     users and workspaces): a *Claude* card with a key field (write-only: the page never gets the key back, it
     shows only "set, ends in …4f2a"), *Test* (one tiny request: works / wrong key / no credit / no network),
     *Remove*, and the model choice. The key is stored on the Pi in `state/secrets.json` (file mode 600,
     gitignored, never logged); `ANTHROPIC_API_KEY` in the environment still works and wins. The panel
     already asks for its password (HTTP Basic, random per run unless `web.password` is set); M1.4 adds
     proper logins; the system prompt from
     `config/personality.yaml` (short spoken sentences, no markdown, the language it heard, the time of day);
     the conversation kept for the session and forgotten after ~10 min of quiet; prompt caching on the fixed
     part. A new reply mode `claude` next to off/echo/simple; if there is no key or no network it says why
     (en/de). The panel's *Listening* card shows the answer and the time to the
     first sentence. Privacy: what it hears now leaves the Pi for the first time, only in `claude` mode, shown
     on the card; privacy on stops it as before.
   - **Memory and tools** (user, 2026-12-02, after the first answers: asked for the weather, it did not know
     where it was; chosen: notes by voice, weather service and web search, the Pi draws cards, a workspace page
     sharing the robot's conversation):
     - **T1. Profile and notes** (done 2026-12-02, Pi tests 254, works on the unit): a *Profile* card on the panel (name, languages, home and hospital city, the
       city picked by the network it is on, "things to know"); "remember …" / "forget …" by voice adds or
       removes notes, listed and editable on the panel; all of it goes into what Claude is told (kept on the
       Pi in `state/`, never in the repo).
     - **T2. Tools** (done 2026-12-02, Pi tests 262; weather 6.9 s and web search 8.1 s on the unit: slice B matters): Claude looks up the weather (Open-Meteo, free, no key) for the current city and searches
       the web (Anthropic's web search, ~$10 per 1000 searches); the spoken answer stays short.
     - **Costs** (user, 2026-12-02; done 2026-12-02, Pi tests 273, works on the unit; status bar layouts too): the robot
       counts what it spends at list prices; the credit entered on the panel (Anthropic gives no balance to an
       ordinary key); budgets per day and month, warned at 80 %, Haiku at the limit (or simple answers); the amount
       on the body's status bar ("Claude $18.40"), always or only when low (amber near, red over).
       Open question (user, 2026-12-02): Haiku as the everyday model and Opus on request ("think carefully"),
       or Haiku calling in Opus by itself; decide after a day or two with Haiku.
     - **T3. Weather card** (done 2026-12-02, Pi tests 289, works on the unit; with the clock card; closed by a tap or "thanks"): the Pi draws the card (icon, temperature, the next hours and days) at the size of
       the body's card area, beside the figure in landscape and below it in portrait; the body fetches it by
       URL (the reserved `image` card; firmware and OTA). Later the same way for other cards.
     - **T4. Archive** (done 2026-12-03, Pi tests 302, works on the unit): every question and answer kept on the Pi in a searchable database (SQLite full-text),
       switchable, deleted after N days.
     - **T5. Workspace** (built 2026-12-03, Pi tests 317; pictures, PDF and Word files answered on the Pi with
       Haiku for under $0.001; archived with their attachments; check by hand on the unit): a `/workspace` page (same password): search and copy the archive, a chat, paste text
       and pictures into the same conversation the robot speaks in. Use from outside home or hospital
       needs M1.4 (logins, HTTPS) first.
   - **B. Speak while it streams** (M5/M7 basics; built 2026-12-03, Pi tests 295; first sentence 2.4–3.0 s with Opus, 1.4–1.8 s with Haiku; with it a small talk switch, off by default; check by voice on the unit): sentences are cut from the stream and each goes to Piper as
     soon as it is complete, so the first sentence plays while Claude still writes the rest; captions per
     sentence; a tap stops the stream, the speech and the mouth together and listens. Target: first sound
     ≤ 2 s after you stop talking (Whisper ~1.7–3 s today is the bigger part; faster STT stays on the list).
   - **C. Emotion without delay** (done 2026-12-04, Pi tests 323; on the unit: `[sleepy 0.5]` shown as the
     first sentence started; new head gestures nod and shake) (M6 metadata): Claude starts a sentence with a short tag (`[happy]`,
     `[curious]`, `[thinking]`, a gesture such as `[nod]`); a stream parser strips it before Piper and sends
     `emotion`/`gesture` to the head and the body as that sentence starts.
   - **D. Follow-up window** (done 2026-12-04; 6 s by default, set on the *Listening* card): after it finishes speaking it listens ~6 s (LEDs green, the face attentive);
     silence returns to waiting. Voice commands still work in the window.
   - **E. Speaking behaviour** (M5; done 2026-12-04, `speech` start/phrase/stop): small head movements at sentence boundaries, looking at the person (radar)
     while speaking, blinks paced to the phrases, no constant bobbing. Lip-sync stays level 1 (loudness);
     level 2 (visemes) only if Piper's phoneme timing turns out cheap.
   - **F. Barge-in by voice** (M5; done 2026-12-04, works on the unit): echo cancellation **on the body** (speexdsp), with the
     codec's own DAC loopback as a sample-aligned reference (not the Pi's play times), so "stop" or talking over it interrupts. Option for later
     (user): a USB microphone on the Pi as an alternative input, so the mic need not be streamed from the body.
   Order A → T1 → T2 → T3 → B → T4 → T5 → C → D → F → E (B moved up, since tools make answers a little
   slower); each slice ends with a check on the unit. Done 2026-12-02: A, T1, T2, costs, T3 (with the clock
   card). Decided 2026-12-03: both, as modes (Haiku with "think harder", the default; auto, where Haiku hands
   hard questions to Opus itself; fixed). Open: weather questions answered by the robot itself within
   the 30 minutes it keeps a forecast (no Claude cost), if wanted.
5. **Finish M2 on the unit, by voice** (after M5/M6): the ruler offsets for the radar (the walk at 70 cm saw
   the line at ~1.1 m, so the old offsets are off), then the checks (sitting still, reflections, two people).
   *Started 2026-12-04:* **"Where am I?"** says the distance from the head, the side and the radar's own
   distance for each person (`radar where`). The log of the 70 cm walk shows the radar itself read 1.04–1.16 m
   there (as at the 1 m line), and the guessed offsets (11 cm right, 24 cm in front) added to it: first a
   distance check at measured spots, then the ruler values, a new walk, and the checks.
6. **Before moving back to the hospital:** add its network (with the fixed address) on the head's Wi-Fi page.
7. ~~**Faster speech-to-text**~~ done 2026-12-07: whisper.cpp (built on the Pi for its processor, 8-bit
   models) with the encoder's window cut to the sentence plus 2 s: base 0.2–0.8 s a sentence on the Pi 5
   (faster-whisper ~3 s, because Whisper always worked through 30 s), the same accuracy on the user's recorded
   sentences, the wake check ~0.3 s (was ~1.5 s); small usable at 0.7–2.5 s. Also done since: M1.4 login
   security (built 2026-12-05, browser checks open), the cameras (M9: pictures, live views, eye contact).
   **Later:** the Pi swap (M12) with the Hailo-8L; the 3D-printed case with an upright slot for the radar.

Incremental milestones, mirroring the [complete project plan](docs/plan/StackChan_AI_Companion_COMPLETE_Project_Plan.md). Each one ends with working, tested software and a
hardware check. Items are not started until the previous milestone is stable
on real hardware.

## Milestone 1: Hardware foundation (done except the radar geometry checks)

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
- [ ] **Hardware bring-up checklist** (HARDWARE.md) completed on the real unit. Steps 1–6, 9 and 14 done; step 8 (PORT.C power) not needed while the radar sits on the body display. Steps 7, 10, 12 and 13 done 2026-10-01. Open: 11 (2–3 people in front of the robot) and 15 (battery current)
- [x] Servo safety at boot and head direction signs verified (2026-09-25)
- [x] Head OTA verified over Wi-Fi
- [x] CoreS3 USB flash, Wi-Fi, device portal, and Pi WebSocket link verified (on the real Pi again 2026-09-30, by its mDNS name)
- [x] LD2450 wiring and radar data verified (2026-09-25, wired to the body display and forwarded to the head over UDP; the PORT.C option stays supported)

## Milestone 1.3: Control panel (Pi website, first part)

- [x] Browser page on the Pi (`:8080`): emotions, head sliders + gaze pad, auto/self-test/diag, body cards, live state, radar plot, console
- [x] Face looks (shape, hair, nose, colours, brows, lashes, lips), body looks (figure, outfit, colours) and combined Looks, emotion and gesture buttons, body orientation (2026-09-30)
- [x] Radar calibration in the panel: Start, ruler values (offsets, height), the raw radar view with your path and the fitted line (2026-11-30)
- [x] A side menu with pages (Home overview, Talk, Workspace, Robot, Radar, Settings, Console), links per page, ☰ on phones; colours Auto / Light / Dark, also on the head's and the body's pages (2026-12-03)
- [ ] Arm control on its own (needs the `gesture` message), neutral-pitch fine-tuning
- [ ] Later parts of the Pi website: transcripts, settings, logs and latency dashboards (see ARCHITECTURE.md)

## Milestone 1.4: Login security for every web page (built 2026-12-05, in use since 2026-12-06; some browser checks open)

Asked for 2026-12-01 (user). Today the control panel uses HTTP Basic auth with one shared password, and the
head's and the body's device consoles have no login at all (only the body's firmware upload needs the OTA
password).

- [x] Stronger login for the control panel (not one shared password sent with every request): a session cookie
  over HTTPS, the password changeable on the panel, *Log out everywhere* (2026-12-05)
- [x] **HTTPS with the robot's own CA** (user, 2026-12-05): installed once per computer or phone; pairing for the
  head and the body (a code on both screens), the device link over TLS with client certificates
- [x] **The body camera locked to the Pi (2026-12-05):** `X-Camera-Key` on every camera route, the key from the Pi
  (`camera_key`); the panel's live view relayed by the Pi. Still open: the body's settings page can change
  `pi_host` (closed by the logins below)
- [x] A login for the head's and the body's device consoles too, including their settings and actions
- [x] **One login for all three** (user: "go to each device's page plus Companion Control without entering a
  password once a login has occurred from one of the three"): links carry it, a login page asks the others first
- [x] Keep it working without the internet and without the Pi where it does today (the device pages check the
  password themselves; the OTA password is their maintenance login); secrets stay out of the repository
- [x] Docs: UsersManual (logins, the CA, pairing, a forgotten password), ARCHITECTURE, PROTOCOL
- [x] **Rollout on the unit** (2026-12-06): the Pi, the body and the head updated, both paired and on TLS,
  `allow_plain` off; one login across the three pages confirmed by the user
- [ ] The remaining browser checks: logins with the Pi off, *Log out everywhere*, the CA on the iPhone, the head's
  face frame rate during a page load

## Milestone 1.1: StackChan device console

*First part done 2026-10-03:* the head's own page (status, follow people, radar plot, calibration in use, head buttons, links to the body and the panel). Still open below: logs, OTA upload, the AP fallback. **Done 2026-12-01:** Wi-Fi for several places on the head (below).
The body got OTA upload (with rollback) and its log on its page on 2026-10-03; the head's OTA is ArduinoOTA (`cores3_ota`).

A standalone debug and settings website on the StackChan. It works without the Pi or internet (see ARCHITECTURE.md "Web interfaces").

- [x] Arduino `WebServer` portal, started once Wi-Fi is up: the head's page (status, follow people, radar plot, head buttons) and the Wi-Fi page
- [x] **Several Wi-Fi networks (user, 2026-12-01):** the head keeps up to 8 saved networks (NVS, seeded from `secrets.h`: `WIFI_SSID`, `WIFI_NETWORKS`, `WIFI_STATIC_IPS`), each with its own fixed address, in a preferred order. It scans, then joins the most preferred network in range. The head and the body share one Wi-Fi page (`shared/web/wifi-setup.html`, the same routes on both): reorder, forget, add, addressing. The body scans at start-up too (it used to try an out-of-range network first, ~15 s). Its own reconnect replaced the driver's (the `WiFi.reconnect()` overlap is gone)
- [ ] Access-point fallback with a captive Wi-Fi setup page, as on the body (today a head with no saved network in range waits; add networks beforehand); more settings in NVS (Pi host, rates, brightness)
- [ ] Pages: live logs (PSRAM ring buffer, filters, download), diagnostics, OTA upload (the body has log and upload pages already)
- [ ] Optional batched log persistence to microSD, which must not cause face frame drops
- [ ] Gzipped assets in a LittleFS partition; no external resources
- Acceptance: with the Pi switched off, the StackChan can be set up, calibrated and debugged from a phone browser

## Milestone 1.2: Body display (ESP32-P4), pulled forward

A 7" ESP32-P4X-Function-EV-Board below the StackChan head shows the robot's body, reacts to emotions and
shows information cards. Pulled forward on 2026-09-25 to use the wait for the LD2450 cable; it runs in
parallel with the Milestone 1 hardware bring-up. The P4 firmware is seeded from the author's
[SpectraLab-P4](https://github.com/JFG3rd/SpectraLab-P4) (Wi-Fi manager, display, keycaps, web server).

- [x] **Slice A, Pi multi-device server:** one path, `role` in `hello` (missing = head), one session per role, `emotion` broadcast, `display_show`/`display_clear`, `body_state`, `touch`, `button`, `privacy`; console `devices`, `emotion`, `body …`, `ping body|all`; body simulator; schemas and tests
- [x] **Slice B, shared C++ protocol library** for the head and body firmware (`shared/firmware/`): `Protocol` and `Timing` moved; `emotion`, `display_show`/`display_clear` parsing, `role` in `hello`, `body_state`/`touch`/`button`/`privacy` encoders
- [x] **Slice C, `p4-body-firmware/`:** ESP-IDF skeleton from SpectraLab-P4 (Wi-Fi via the C6, display, touch, keycaps, device console), Pi link, BodyModel, body view, text cards, status overlay. Builds for both boards; 25 native tests then (34 now), since verified on hardware
- [x] **Slice D, hardware bring-up** of the P4X (checklist in HARDWARE.md): flashing, Wi-Fi, Pi link, emotions, cards, touch, keys and resilience verified; layout reworked after the first look; portrait and landscape both supported (a console setting, following the 3D model); LEDs verified. Running with the head against the real Pi verified 2026-09-30, including a Pi reboot
- [x] Radar on the body display, forwarded to the head over UDP (option A; the head's PORT.C stays supported)
- [x] Body follows the face: skin colour and background
- [x] **Captions (2026-12-01, user):** what the robot says and what it heard, centred under the body; plain
  (a dark strip) or comic (a speech bubble with a tail for the robot, a yellow box for you); on/off and the style
  on the panel's *Body Display* card (`body captions on|off`, `body captions style plain|comic`; new `caption`
  message). Hidden under a full-screen card
- [x] **Menu and updates (2026-11-30):** a full-screen menu (status like the head's, live radar plot, volume and brightness, speaker mute, privacy, radar calibration); an update screen during firmware uploads over Wi-Fi; uploads over Wi-Fi fixed (ESP-Hosted buffers in PSRAM) and verified; fixed addresses per Wi-Fi network from `secrets.h`; the radar's baud rate found automatically
- Keycaps: Key 1 "Talk" (click; hold 2 s = restart), Key 2 "Privacy" (red LED while on)
- [ ] **Body looks (user, 2026-09-25):** changeable clothes and body type. *First step done 2026-09-30:*
  `body_style` with figure (neutral, masculine, feminine), outfit (pants, skirt, dress) and colours, plus
  eyelashes and lips on the face and combined looks in the control panel; a robot figure (2026-10-03). Still open: more outfits
  (sleeves, collars, accessories) and choosing the look in the device console and by voice. The body is already drawn from a colour set and a few proportions (waist, hips as shares of the chest), so this becomes an "outfit + body type" setting: outfits (pants, skirt/dress, colours) and silhouettes (feminine, masculine, neutral via shoulder/waist/hip ratios), chosen in the device console, the control panel, or later by voice
- Later: weather/image/diagram cards, body gestures, P4 camera (shares I2C pads with touch), P4 mic as an audio route. The P4 speaker as the voice output is planned in Milestone 4

## Milestone 2: Spatial attention and radar tracking

Goal: StackChan appears to watch and follow a person naturally using radar alone.

Built 2026-10-03 (head 116 native tests, 128 now). Following verified on the unit 2026-11-30 (after mounting the radar upright and the ownership fix below); the other on-unit checks are still open.

- [x] `SpatialAttention` (host-tested): up to 4 tracks, association, α-β filtering with velocity and a 100 ms prediction, coasting through dropouts (the LD2450 drops people who stand still), confirmation before a new track counts
- [x] State machine: `NO_TARGET → ACQUIRED → FOLLOWING → TEMPORARILY_LOST → REACQUIRING → RELEASED`; no switching on single bad frames
- [x] Selection (user, 2026-10-01): **the nearest person**; a nearer one takes over only when ≥ 20 cm nearer for ≥ 0.5 s, so two people at the same distance don't make the head flick
- [x] **Ghost targets:** the LD2450 reports reflections as extra, steady targets (one at 2.6 m in the hospital room). A track that never moved for 30 s is static, its spot is remembered, and static tracks are never chosen; the person being followed is exempt (someone sitting still at the desk)
- [x] GazeController, natural model: the eyes go there at once, the head starts 150 ms later and turns there, the eyes recentre; small changes move only the eyes; what the head cannot reach (beyond its limits, below level) the eyes cover. `look` uses the same model
- [x] Radar is fixed to the body, so targets are in the body frame (no head-yaw compensation needed)
- [x] **Radar mounting calibration (user, 2026-09-25):** `radar_cal` saved on the head and applied to every target; a guided routine on the Pi with prompts on the body's touchscreen (≡ Menu), the control panel and the console. **Reworked 2026-11-30:** you walk a line parallel to the face twice; the Pi follows you, fits a line to each walk and finds the sign and the turn; the offsets and the height are ruler values typed in. A live radar plot on the body and in the panel, spoken prompts. The 3-spot calibration of 2026-10-01 is superseded; the LD2450 must stand **upright** (lying flat it measured almost no sideways position)
- [x] Turning following on takes the head back from manual control; manual control ends 60 s after the last `look`/`head` while following is on (2026-11-30: the head stayed put after a gaze-pad look)
- [x] `AUTO_TRACK` is radar-driven when **following is switched on** (`track`, a saved setting, off by default: the head stays still after power-on until then); `state.tracking` and `presence.provisional: false` report it
- [x] Where people's faces are (above, level, below the robot's eyes, or cm) is a setting too, since the robot's place is not known in advance
- [x] Diagnostics: `state.attention` (state, track, position, velocity, direction, tracks, ghost spots); the control panel shows it and rings the chosen person on the radar plot
- [x] Host tests: walking and stationary person, dropouts, disappearance/reappearance, steady ghost, crossing people, nearer person, equal distance, jitter, radar silence
- [x] Walk calibration on the unit at 70 cm (2026-12-01): turned 7.3° to the robot's left, the two walks within 3.5° and 1–2 cm from straight. The first save had left and right reversed (a pause in the middle of the line was taken as the start of the first walk; fixed: the start must be clearly to one side); corrected by hand to sign −1, aim +7.3°
- [ ] The ruler offsets: the radar saw the 70 cm line at ~1.1 m, so it sits further back than the old offsets (11 cm right, 24 cm in front) say
- [ ] **Voice commands for the radar calibration** (user, 2026-12-01; needs M4 slice B): see Milestone 4
- [ ] On the unit: follow a walking person, hold still for a still person, ignore the ghost, release and reacquire, two people (also HARDWARE step 11); tune `GAZE_HEAD_RATE_DEG_S`, the dead zone and the face height
- [ ] Later: speaking activity and camera identity in the selection; a conversational lock (stay with the person being talked to)

## Milestone 3: Procedural Face and Local Life

Started early (2026-09-25) with a basic face; **largely done 2026-10-03**: springs and anticipation, per-eye
blinks and winks, mood-dependent blink rate and gaze pace, micro-saccades and look-aways, idle drowsiness and
sleep, drawing in its own task, many looks (shapes including a robot helmet, hair, width and height), and an
expression gallery on the Mac. Open: a live simulator window and faster drawing.

- [x] FaceEngine (parametric eyes, pupils, lids, brows, mouth) replaces StatusView (the status screen on a tap)
- [x] Face looks: shapes, hairstyles, noses, colours, eyelashes, lips (`face_style`, saved on the head)
- [x] BlinkEngine: normal, double and sleepy blinks; per eye: one eye trailing now and then, occasional winks (happy, curious); the rate follows the mood (2026-10-03)
- [x] Gaze on the face: glances, micro-saccades, the thinking gaze, look-away and return during a long steady look; the pace follows the mood (2026-10-03)
- [x] ExpressionMixer with continuous emotion parameters and per-parameter transition times
- [x] IdleBehaviour: drowsy after 5 min without interaction, asleep after 15 (the lids breathe), waking on a message, a tap or someone arriving (a blink, a brief surprise, then the previous mood); eyes only (2026-10-03)
- [x] Protocol: `emotion` message (nine emotions, with `angry`)
- **Expressiveness goal:** clearly more expressive eyes than existing StackChan faces (not two static circles):
  - each eye has its own shape: upper and lower lids as curves, lid tilt (angry, sad, sceptical), squint, and happy "^ ^" arcs
  - pupils: size (interest, surprise), specular highlights, independent convergence
  - [x] animation principles: anticipation, overshoot and settle (spring dynamics), squash and stretch on blinks and surprise (2026-10-03)
  - eyes counter-rotate briefly while the head turns, then recentre (ties into the M2 gaze/head model)
  - [x] emotion changes blink rate, saccade frequency and lid tension, not just a pose swap (2026-10-03)
  - optional brows or upper-lid shapes for fine emotions
- [x] Rendering: the face draws in its own task on the other core (ScreenTask); the main loop's slowest pass went from ~37 ms to ~5-10 ms (2026-10-03). A frame still takes 30-40 ms with shape and hair; faster drawing (partial updates) later
- [x] Expression gallery on the Mac (`tools/face_gallery.sh`): the real FaceEngine draws every mood on three looks plus blink, wink and glance frames into PNGs and an HTML page (2026-10-03)
- [ ] Live desktop simulator window (SDL) with sliders, later
- Acceptance: with no Pi conversation active, StackChan still looks awake and attentive

## Milestone 4: Raspberry Pi Speech Foundation

- Audio routing abstraction: Pi mic + Pi speaker, StackChan mic + speaker, or mixed. **Preferred output candidate (user, 2026-09-25): live-stream answers from the Pi to the body display's speaker** (ES8311 codec + 3 W NS4150B amp on the P4 board, speaker already connected); `audio.output: body`
- Capture, VAD, speech start/end, silence thresholds, noise handling
- Low-latency STT with partial transcripts and latency marks
- Listening / hearing / processing states pushed to StackChan immediately
- TTS abstraction: chunked/streaming output, cancellation, queueing, voice config (test phrases, no Claude yet)

Decided 2026-10-03 (user): the body board's mic, speech-to-text on the Pi 5, local Piper voices on the body's speaker, English and German.
- [x] A. The body speaks (built 2026-10-03): `/audio` link, ES8311 playback with a jitter buffer, Piper en/de on the Pi, `say`/`volume`/`voice stop`, panel *Voice* card. Tests: body 34, Pi 174
- [x] Verified on the unit (2026-10-03): English and German from the body's speaker, no gaps (0 underruns over 7.5 s), first sound 130–320 ms after the command, also the first sentence after a restart
- [x] B. The body listens (done 2026-12-01; user: tap-to-talk and always-listening both, switchable; base vs small measured; English/German detected per sentence):
  - [x] Stage 1: the body streams its mic (`mic_pcm`, 20 ms) only while the Pi asks and privacy is off; `listen record` saves a WAV with the levels. Verified: 0 of 400 frames lost; speech 35 dB above the room; mic gain raised to 30 dB (peaks −6..−12 dBFS at 60–70 cm)
  - [x] Stage 2: an energy endpointer (learns the room, 0.8 s pause ends a sentence) and faster-whisper (int8, 4 threads), English or German per sentence; `listen`, `listen model`. Measured on six read sentences: **base** 10 % wrong words, ~3.2 s per sentence; **small** 7 %, ~9.5 s. Default **base**. Whisper always processes a 30 s window, so the time hardly depends on the sentence length
  - [x] Stage 3 (2026-12-01): the Talk key and an on-screen Talk button; the three modes (panel, `listen mode`); privacy stops all; the body's status bar shows the mode and listening/thinking (new `listen_state` message), the Talk button changes colour; "I heard" on the body and in the panel; transcripts out of the log by default (`listen log on|off`) after a phone call was transcribed by a false wake. Verified: Talk → "Hello robot" in 2.9 s; the wake phrase heard. Then (user, 2026-12-01): a tap on top of the head talks too (its touch sensor), and the head's LEDs turn green while it listens. Wake trigger tightened to 0.7 twice in a row. Later the same day (user): the panel's *Listening* card shows the wake phrase in use and changes it (hey jarvis, hey mycroft, alexa, hey rhasspy installed; `listen phrase`), and a head-tap sensitivity slider 1–16 (new `top_touch` message, saved on the head, default 13). The head sent taps nobody made (two recorded the room), so a head tap must now reach all three zones of the sensor and last ≥ 80 ms, and Talk does nothing while privacy is on; verified on the unit. Body keycaps: Talk blue, Privacy green (red while on), LEDs rewritten every 3 s after start-up writes were lost; a fast LED flicker remains (suspected the body's new power supply). Then your own phrase typed on the card, spotted by Whisper tiny at once (stage 1). Stage 2 the same day: *Train a model* builds a wake-phrase model for a typed phrase on the Pi (~25 min the first time), checked by Whisper on each trigger; "hey robot" trained and in use. Daily-use checks are step 1 of *Up next*
  - [ ] (planned shape, kept for reference) the Talk key; three modes in the panel: **tap to talk** (default), **wake phrase "Hey Robot"** (user, 2026-12-01: openWakeWord on the Pi's CPU, a custom phrase trained without recordings; then it answers and listens to one sentence), **always listening**; privacy stops all three; listening/thinking shown on the face and the body; the text on the body and in the panel
  - [x] **Faster speech-to-text (2026-12-07):** whisper.cpp (pywhispercpp built on the Pi: 2.3× faster than the ready-made wheel) with 8-bit models and the encoder's window cut to the sentence plus 2 s (with 1 s, short words came out in other languages and sentences repeated). The language is decided first (English or German only), timestamps stay on (without them short sentences repeated three or four times), sound labels such as `[BLANK_AUDIO]` are dropped. On the Pi 5, base: **0.2–0.8 s** a sentence (faster-whisper: ~3 s for any length), the same or better on the user's seven recorded sentences; tiny 0.13–0.5 s (the wake check); small 0.7–2.5 s. faster-whisper stays as the fallback (`listen engine`); the model choice is now kept. `tools/get_whisper_cpp.sh`. Next step, if wanted: a streaming recogniser, or the Hailo after the Pi swap
- [x] **Voice commands and replies for the radar calibration** (user, 2026-12-01; built the same day, with general commands: stop, privacy on, follow me, louder/quieter, help): reaching the body's screen from the line on the floor is awkward. Say "start", "ready", "save", "again", "cancel" (and the German words) instead of tapping; the robot already speaks the prompts and should also say the result (left/right, the turn, how well the walks agree) and confirm a save. Built on slice B; the first use of voice commands, a pattern for the rest (e.g. "follow me", "look here"). Every guided session (radar calibration, recording test sentences for speech-to-text) gives a clear spoken start cue ("start now") and listens for the answer, so nothing needs the screen (user, 2026-12-01)
- [x] Lip-sync level 1 (brought forward from M5, user 2026-10-03): `mouth` levels from the speech's loudness, timed to the body's playback
- [x] C. The robot answers (2026-12-01): replies off / echo / simple answers (en/de); the head's face curious while listening and thinking while transcribing (from `listen_state`; the body's status bar already shows both); a Talk tap while it speaks stops it and listens; the panel shows replies and timings. Still open: stop by voice while it speaks (needs echo cancellation: the mic hears the speaker)
- [ ] D. Panel (transcripts, latency) and docs. Partly done with C: the *Listening* card shows each sentence with its reply and timings; still open: a latency summary and the wake hit/reject counts (step 1 of *Up next*)

## Milestone 5: Audio Output, Lip-Sync and Speaking Embodiment

- Choose the final mic/speaker route after measuring latency, quality, echo, complexity and CoreS3 load
- LipSync level 1 (amplitude envelope) done in M4; level 2 (visemes/phonemes, if the TTS provides timing)
- Coordinate mouth, blinks, gaze, small head movement and expression during speech
- Barge-in foundation: stop TTS and mouth, switch to listening, reset the pipeline cleanly
- Planned with M6 (2026-12-02): slices B, E and F of *Up next* step 4; an optional USB microphone on the Pi (later)
- [x] B. Speak while it streams (2026-12-03): sentences spoken as Claude writes them
- [x] E. speaking behaviour (2026-12-04); F. barge-in by voice, echo cancellation on the body (2026-12-04). Later, if wanted: a USB speakerphone on the Pi

## Milestone 6: Claude Conversational Brain

- Anthropic API streaming client; model from configuration (`CLAUDE_MODEL`); retry, timeout, cancellation
- Personality from `config/personality.yaml`; conversation context and token management
- Emotion/gesture metadata that never delays speech (see ARCHITECTURE.md)
- Planned with M5 (2026-12-02): slices A, C and D of *Up next* step 4; Claude Opus 5.5, a follow-up window
- [x] A. Claude answers (2026-12-02): async streaming client, the API key on the panel (write-only, `state/secrets.json`), Opus 5.5 / Sonnet 5.5 / Haiku 5.5, the conversation forgotten after 10 quiet minutes, spoken errors en/de, server-side refusal fallback
- [x] T1. Profile, places (by network) and notes by voice, told to Claude at the start of each conversation; spoken notes tidied by Haiku
- [x] T2. Tools: the weather (Open-Meteo, kept 30 minutes, set on the panel) and Anthropic's web search (3 per answer), with cited sources on the panel
- [x] Costs: list prices per answer, the credit entered on the panel, daily and monthly budgets, Haiku at the limit; the amount on the body's status bar
- [x] T3. Cards the Pi draws and the body fetches (`image` card): the weather card and the clock card
- [x] C. Emotion tags; D. the follow-up window; T4 archive; T5 workspace (see *Up next*)
- [x] CLI grows `emotion <name|params>` and `gesture <name>` (done early: `emotion NAME [I]`, `gesture tantrum|thinking [I]`)

## Milestone 7: Streaming, Latency Optimization and Emotional Synchronization

- Overlap STT → Claude → phrase chunking → TTS → playback → face, guided by JSONL latency traces
- Phrase-level emotion timing (no reactions arriving after their phrase), thinking and uncertainty cues
- [x] First gestures, pulled forward: `tantrum` (head shake, look at the ceiling, body huff) and `thinking` (head turns toward the eyes)
- [x] GestureEngine: nods, shakes, tilts, recoil, lean-in, look-away/return as offsets on the attention base pose (2026-12-07: tilt with `curious`, recoil with `surprised`, lean_in as a Claude tag, look_away at the start of speech; approved by the user on the unit)

## Milestone 8: Personality, Memory and Contextual Behavior

- Configurable personality (style, verbosity, humor, expressiveness, gesture intensity, idle activity, voice)
- Memory layers (conversation, summaries, preferences, people, facts), selectively retrieved
- [x] First layer, pulled forward (2026-12-02, T1): the profile, places and notes by voice; Claude saving notes itself (option 1C) later
- Slowly decaying emotional state owned by StackChan/Pi; Claude only influences it
- Contextual behavior: return after absence, quieting after inactivity, reacting to interruption

## Milestone 9: Cameras (Head and Body), Face Detection and Identity Fusion

Two cameras (user, 2026-12-04: the body now has its 2 MP MIPI-CSI camera fitted). The **body camera** is fixed
in the base with a wide view of the room and sits on the P4 (ISP, hardware JPEG/H.264, enough for face
detection on the device): the camera for pictures. The **head camera** (CoreS3 GC0308, 0.3 MP) is in the face
and moves with the head: low resolution, but it sees where the robot looks, for eye contact.

**Body camera (P4, 2 MP MIPI-CSI: an SC2336, 1280×720)**, pictures on request **done 2026-12-04** (pulled forward):
- Built from SpectraLab-P4's `qr_scan` (esp_video 2.3.0, the IPA tuning script and the esp_ipa strip), with its three
  limits solved: the board's I2C is one shared `i2c_master` bus (`components/board_i2c`; the GT911 via
  `esp_lcd_new_panel_io_i2c_v2`, a vendored es8311 on it, esp_video with `init_sccb = false`), so touch and audio
  keep working; the camera opens once at start and only streams for a picture (buffers queued again after
  `STREAMOFF`, or the second picture waited forever); a task below LVGL's priority. 10 of 10 pictures in a row,
  ~0.9 s each (0.7 s for the auto exposure), hardware JPEG ~90 KB.
- [x] **Pictures on request** (2026-12-04): *What is this?* (Claude says what it sees) and *Scan* (the text on the
  Workspace page, a short summary spoken), by voice, from the panel's menu, the body's menu and *Take a picture*
  on the Workspace page; through the T5 path, kept in the archive with the answer; the photo shown on the body.
- [x] **Viewfinder and live view** (2026-12-04): a live picture beside the body with a 3-2-1 countdown before each
  photo (a tap takes it at once); the panel's *Camera* card with a live view (relayed by the Pi since 2026-12-05).
- [ ] Maybe: 1920×1080 photos for small print (the sensor's other mode; twice the tokens); faces found on the P4.
- A live view on the panel / device console (LAN only) for aiming and setup.
- **Presence and faces on the P4** (ESP-DL face detection): direction and size of faces to the Pi; confirms
  that a radar target is a person (the still-sitter "ghost" of LD2450 firmware 2.14), wakes the robot when
  someone looks at it.

**Head camera (CoreS3 GC0308):**
- [x] **Pictures on request and a live view** (2026-12-06, slice 1): *What do you see?* / *Look at me* (the body keeps
  *What is this?* and *Scan*), the Camera card's Body/Head choice, `camera head see|snap`; locked to the Pi (the same
  camera key); the head follows the body's privacy (a crossed-out eye, the camera off, fail closed). ESP-IDF's camera
  stack (2.2 KB of internal RAM while open); 640 × 480 at ~8 frames a second, ~1 s a picture.
- [x] **Eye contact, first version** (2026-12-06, slice 2): faces found **on the Pi** (OpenCV YuNet, ~7 ms a frame on
  the Pi 5) in the head's live view, each frame stamped with the head's pose; the head (`lib/EyeContact`) adds a
  limited, smoothed correction to the radar direction for the person it follows. On the head itself it did not fit:
  the framework's ESP-DL lacks the face model's layers (PRelu and six more) and cost ~10 KB of internal RAM (the
  trial was dropped). The camera's field of view measured on the unit (2026-12-07, `vision fov`: 52° × 33°);
  the pitch gate widened to 75° (the radar has no height).
- [ ] **Eye contact on the Hailo-8L** after the Pi swap: a `HailoDetector` (HailoRT, a face model compiled for the
  Hailo-8L, e.g. SCRFD or RetinaFace from the Hailo Model Zoo), `vision.backend: hailo`; then also faces in the body
  camera's wide view and recognition (M10), and a faster head stream.
- **Eye contact:** after the radar has turned the head, the face in view fine-tunes the aim and the gaze.
- Face present / facing the robot feeds attention, later identity.
- A snapshot of what the head looks at, when it points at something.

**Both, with the radar** (radar stays primary):
- Fuse radar targets with the faces from both cameras: the body's fixed wide view gives the direction, the
  head camera the fine aim; target continuity, conversation state and speaking activity as before.
- Identity model with explicit uncertainty (unknown, known, active speaker, conversational partner).
- Option (user, 2026-12-01): the user has a **second Raspberry Pi 5 with a Hailo AI accelerator** (not the robot's Pi; no Pironman case, so no PCIe conflict). With a Pi camera at the robot's face it would run face/person detection, recognition and pose at full video rate with little CPU. Likely shape: a vision node that sends faces to the companion on the robot Pi; or the companion moves to it. Now the fallback if the P4 and the CoreS3 are not enough. To check: which Hailo board (a Hailo-10H could also speed up speech-to-text)

**Privacy (both cameras):** the privacy key stops both, enforced on the devices like the microphone; a visible
cue (a camera icon on the body's status bar and on the face) whenever a camera captures; pictures go to Claude
only on an explicit request and stay on the Pi, with retention limits and delete.

## Milestone 10: Speaker Identification and Multimodal Conversation

- Speaking-activity and speaker-identification cues feed target selection
- Selected images (mostly the body camera's pictures, M9) sent to Claude only on explicit triggers; no continuous camera streaming to the cloud

## Milestone 11: Tools, MCP and Smart-Home Integration

- Tool execution on the Pi: MCP, Home Assistant/HomeKit, calendar, reminders, weather, timers, music
- [x] Pulled forward (2026-12-02): the weather (`get_weather`) and web search as Claude's tools; the clock card
- **Everyday functions** (user, 2026-12-08: "what other special functions can you come up with and build as
  standards?"; all eight chosen). Common questions answered on the Pi without Claude (strict voice commands),
  free-form ones by Claude with the same functions as tools; cards on the body, no firmware changes; things said
  unasked wait for someone near, a free robot and the end of the quiet hours (`announce.py`):
  - [x] 1. Weather (2026-12-08): kept an hour (5–360 min); "what's the weather / tomorrow / the air" answered
    on the Pi; the DWD's official warnings (moderate and above by default): a red card, the status bar, said
    once; air quality and pollen
  - [x] 2. Timers, alarms, reminders and medication (2026-12-08): by voice in English and German (a parser for
    times and durations on the Pi), Claude's tools, the panel's Reminders card, the console; a chime, the words
    and a card, again every 5 minutes (3 times) until "done", a tap or "snooze"; a timer counts down on the
    status bar
  - [ ] 3. Morning briefing; shopping and to-do lists
  - [ ] 4. News headlines (tagesschau, BBC); public-transport departures (BVG/VBB)
  - [ ] 5. Internet radio (PyAV on the Pi; 16 kHz until the audio link is widened)
- StackChan shows thinking / working / success / failure; tools never block local animation

## Milestone 12: Polish, Reliability and Deployment

- [x] Pulled forward (2026-09-30): the companion as a systemd user service on the Pi (`tools/pi_setup.sh --service`), restart on failure, back after a reboot; devices find the Pi by its mDNS name
- [ ] **Swap the two Pis (user, 2026-12-01; planned for 2026-12-05):** the companion moves to the Pi 5 with the Hailo HAT+ (it runs Scrypted today, which doesn't use the Hailo), and Scrypted moves to the robot's Pi in the Pironman 5 case. Found 2026-12-04: the Hailo Pi starts from its SD card's boot partition with its system on a 1 TB NVMe on the HAT (a PCIe switch with the Hailo and the NVMe slot, `dtoverlay=pciex1-compat-pi5,no-mip,mmio-hi`), Scrypted in Docker with a fixed address on the Pi itself; the robot Pi runs wholly from its SD card (its 256 GB 2242 NVMe holds an old, unused install). Both run Raspberry Pi OS trixie, so the media move as they are:
  1. Backups: the companion's `state/`, `config/`, `companion.env` and service files to the Mac (done 2026-12-04, `~/Backups/JFGPIRobot1-2026-12-05`); a fresh Scrypted backup from its dashboard.
  2. The FRITZ!Box: delete both Pis' entries (it knows boards by MAC; it once answered for an old name, see HARDWARE.md), so the companion's new board doesn't get Scrypted's address or name.
  3. On the companion: `sudo tools/pi_swap.sh prepare` (the HAT's PCIe line in, the Pironman overlays out, `pironman5` off; the original kept as `config.txt.pironman`), then power off. Power off the Hailo Pi.
  4. Move: the companion's SD card into the Hailo Pi (its NVMe slot empty: it tries NVMe first, so not the old 256 GB drive); Scrypted's SD card **and** its 1 TB NVMe (2280) and the USB backup SSD to the Pironman 5 (the 256 GB drive comes out).
  5. Companion: `tools/pi_swap.sh check`; `sudo tools/pi_swap.sh hailo`, reboot, `hailortcli fw-control identify`; head and body connect (they find `jfgpirobot1.local`), the panel opens; reserve its old address for its new MAC in the FRITZ!Box.
  6. Scrypted: on its fixed address, cameras and recordings work, the backup SSD mounted; then the Pironman software (`pironman5`: fans, display, power button).
  7. Back if needed: `sudo tools/pi_swap.sh undo` on the companion's card, the media back in their boards.
  Later: the companion onto an NVMe on the HAT (the 256 GB drive if the slot takes 2242); the Hailo serves the cameras (M9: eye contact moves to the Hailo-8L, `vision.backend: hailo`) and perhaps speech-to-text.
- [x] Pi reinstalled from scratch 2026-11-29 with the scripts (a `pi_setup.sh --service` bug fixed on the way); body and head updates over Wi-Fi both work
- [ ] systemd services, automatic restart, watchdogs, Wi-Fi/WebSocket/API/STT/TTS/radar failure handling, degraded modes
- Automated Pi setup, firmware build/upload/OTA, configuration backup
- Health, version, latency, radar, network, audio and Claude status in one diagnostics view
- Pi companion website: transcripts and camera images (download, delete, retention), settings, logs and latency dashboards; grown gradually from M4 (logs/latency), M6–M8 (transcripts, memory) and M9 (images). Done so far: the archive and the workspace (M6), the *Logs* page with all logs on one clock (2026-12-07)
- Runtime configuration for personality and services without recompiling firmware

## Later (optional)

Additional sensors · touch interaction · wake word · local fallback commands and offline mode ·
multiple StackChan units · room-to-room presence · object recognition · optional raw radar
telemetry mode.
