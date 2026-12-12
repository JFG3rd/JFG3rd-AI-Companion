# Setup and Technical Guide

Everything needed to install, flash, connect and maintain the robot. For everyday use (what to say, what the
buttons do) see the [User Manual](UsersManual.md).

**Contents:** [The three devices](#the-three-devices) · [Raspberry Pi](#raspberry-pi) ·
[Head firmware](#head-firmware-stackchan-cores3) · [Body firmware](#body-firmware-esp32-p4x) ·
[Wi-Fi for several places](#wi-fi-for-several-places) · [Logins, HTTPS and pairing](#logins-https-and-pairing-admin) ·
[Web pages and network ports](#web-pages-and-network-ports) · [Console](#console) ·
[Simulator and development](#simulator-and-development) · [Bring-up order](#bring-up-order) ·
[Tuning](#tuning-and-details) · [Watchouts](#watchouts-and-lessons-learned) ·
[PlatformIO versions](#platformio-versions) · [Pi software cleanup](#pi-software-cleanup)

## The three devices

| Device | Address | Purpose |
|---|---|---|
| StackChan head (M5Stack CoreS3) | `<stackchan-ip>` | Face, servos, radar reflexes, head camera, device console |
| Body display (ESP32-P4X) | `<body-ip>`, or `stackchan-body-xxxx.local` | Body, speaker, microphone, camera, keycaps, device console, radar bridge |
| Raspberry Pi 5 | `<pi-ip>` / `<pi-hostname>.local` | The companion: device server, speech, Claude, control panel |

Use the addresses your own network assigns, and keep them out of the repository. The head, the body and the
Pi must reach each other on the local network; only the Pi talks to the internet (Anthropic, Open-Meteo,
Bright Sky), over HTTPS.

**Where to find the addresses:** the head's status screen (tap its face) and the body's status bar show their
IPs; the body also answers as `stackchan-body-xxxx.local` (the name is in its boot log and on its console page).

**Which companion the devices use:** paired devices connect to `wss://<pi-ip>:8766/stackchan`, new ones pair over
`ws://<pi-ip>:8765/stackchan`. The head takes the address from `PI_HOST` / `PI_PORT` in
`stackchan-firmware/include/secrets.h` (reflash to change it); the body from its device console (*Pi host*,
applied at once). During development the companion may run on a laptop; then that laptop's address goes in both
places. Pointing both at the Pi's mDNS name (`<pi-hostname>.local`) lets them follow the Pi when its address
changes.

## Raspberry Pi

Tested on a Raspberry Pi 5 (8 GB) with Debian 13 (trixie) and Python 3.13, in a Pironman 5 case (reinstalled
from scratch on 2026-11-29 with these steps). Any Raspberry Pi OS / Debian 12 or newer with Python ≥ 3.11 works.

**Use a proper power supply** (the official 27 W, 5 V / 5 A). Speaking keeps all four cores busy; with a weaker
supply the Pi reports under-voltage (`vcgencmd get_throttled` not `0x0`) and can switch off, and files written
shortly before are then lost (2026-10-03: the Python environment and the voices). Run `sync` after big installs.

### Check the clock and routes

The Pi needs internet access to download packages, and a correct clock, or HTTPS certificate checks fail.

```bash
ssh <pi-user>@<pi-ip>
date            # must be current
ip route        # expect: default via <home-gateway>
```

If the clock is wrong:

```bash
sudo timedatectl set-ntp true
sudo systemctl restart systemd-timesyncd
date
```

If NTP cannot reach the internet, set the time from the Mac:

```bash
ssh -t <pi-user>@<pi-ip> "sudo date -u -s '$(date -u '+%Y-%m-%d %H:%M:%S')'"
```

### Install

From the repository root on the Mac:

```bash
tools/deploy_pi.sh <pi-user>@<pi-ip> JFG3rd-AI-Companion
ssh -t <pi-user>@<pi-ip> 'cd ~/JFG3rd-AI-Companion && tools/pi_setup.sh --service'
```

Or on the Pi itself:

```bash
git clone <this repo> JFG3rd-AI-Companion
cd JFG3rd-AI-Companion
tools/pi_setup.sh --service                      # creates pi-companion/.venv and starts the companion at boot
                                                 # (prints the control-panel password once)
cd pi-companion && .venv/bin/pip install -e '.[voice,listen]' && cd ..   # speaking and listening
tools/get_voices.sh                              # Piper voices, ~1.6 GB into state/voices/, kept across deploys
tools/get_whisper_cpp.sh                         # builds whisper.cpp for the Pi (~2 min), tiny + base models (~125 MB); add `small` for that one
tools/get_wake_models.sh                         # wake phrases (hey jarvis, hey mycroft, alexa, hey rhasspy); NAME for more
tools/get_wake_train.sh                          # once, ~250 MB: lets the panel train your own wake phrase
tools/get_stt_models.sh                          # optional: the faster-whisper fallback's models (~600 MB)
tools/get_vision.sh                              # OpenCV + the YuNet face model (~230 KB) for eye contact
tools/get_fonts.sh                               # DejaVu Sans for the cards (umlauts); no root needed
systemctl --user restart companion
```

The setup creates `pi-companion/.venv` on the Pi. Do not activate the Mac's virtual environment on the Pi or the
other way round. Then open the control panel, enter the Claude API key on the *Claude* card and fill in the
*Profile* card (see the User Manual).

Training a wake phrase downloads ~4 GB of training data once and takes ~25 minutes at low priority; each trigger is
then checked by Whisper tiny on the last 3 s (~0.3 s), which filters the model's false triggers (~0.75 an hour on
everyday audio before the check).

### The service

`tools/pi_setup.sh --service` installs a systemd user service (`tools/companion.service`) that starts the
companion at boot, without a login, and restarts it if it stops. The first run creates the control-panel password,
prints it once and keeps it in `~/.config/companion.env` (mode 600). Day to day:

```bash
systemctl --user status companion     # running? (shows the last log lines)
systemctl --user restart companion    # after a deploy
tail -f ~/JFG3rd-AI-Companion/pi-companion/logs/companion.log   # the full log
```

`journalctl --user -u companion` only works where the journal is kept on disk; the log file always does. After
`tools/deploy_pi.sh`, restart the service to pick up the new code.

**By hand, with the interactive console:** stop the service first, then

```bash
ssh -t <pi-user>@<pi-ip> 'cd ~/JFG3rd-AI-Companion/pi-companion && .venv/bin/companion'
```

Expected: `pi-companion 0.1.0`, `waiting for devices on ws://0.0.0.0:8765/stackchan`, `pi-companion console - type 'help'`.

### What the Pi keeps

Everything personal stays in `pi-companion/state/` (never in the repo, never overwritten by a deploy):
`secrets.json` (the Claude key, the camera key; mode 600), `profile.json`, `looks.json`, `voice.json`,
`schedule.json` (reminders), `archive.db` (the answer archive, SQLite full-text), `stt/choice.json`,
`recordings/`, `voices/`. Configuration is `pi-companion/config/config.yaml` (overrides as environment variables,
e.g. `COMPANION_STACKCHAN__LISTEN_PORT=9000`; the Claude model from `CLAUDE_MODEL`; an `ANTHROPIC_API_KEY` in the
environment wins over the panel's key) and `config/personality.yaml` (the system prompt).

### The head's power log

The head reports its USB input, battery and charging every 5 s. The Pi writes one reading a minute to
`pi-companion/logs/head_power.csv` (rotated to `head_power.csv.1` at 1 MB), warns when the USB input sags below
4.2 V or goes away, and logs the last reading whenever the head drops off. The cable goes into the StackChan's foot,
which passes the power on: from a 5.1 V supply the head reads 4.5–4.7 V, which is normal. Without USB the base's
battery carries the head (about 270 mA); `base_ma` is positive while it discharges. After a restart the log says
why (`the head restarted: ...`), with the crash dump if a crash caused it (and, after a watchdog reset, which tasks
starved); the head erases the dump once read.

### No internet on the Pi?

Check its default route (`ip route`). A fixed gateway from another network wins over the one DHCP offers, so the
Pi can't get out. Let DHCP supply it: `sudo nmcli con mod "Wired connection 1" ipv4.gateway "" ipv4.dns ""` and
`sudo nmcli device reapply eth0` (check the profile name with `nmcli con show`). Change routes only with a way back
(a local keyboard, or a timed rollback). To install without internet, download the packages on the Mac and point
pip at them:

```bash
pi-companion/.venv/bin/python -m pip download -d wheels --only-binary=:all: --python-version 3.13 \
  --implementation cp --abi cp313 --platform manylinux_2_17_aarch64 --platform manylinux2014_aarch64 \
  --platform manylinux_2_28_aarch64 --platform any \
  "websockets>=14,<17" "PyYAML>=6.0" pytest pytest-asyncio jsonschema ruff "setuptools>=77" pip
rsync -a wheels/ <pi-user>@<pi-ip>:wheels/
ssh -t <pi-user>@<pi-ip> 'cd ~/JFG3rd-AI-Companion && PIP_NO_INDEX=1 PIP_FIND_LINKS=$HOME/wheels tools/pi_setup.sh'
```

Use the Pi's Python version (`python3 --version`) for `--python-version` and `--abi`.

### A fixed Pi address per place

The Pi can keep one fixed address next to the one DHCP gives it; the devices and the panel find it by name either
way. When the Pi moves to another network, switch the fixed address to one in that network's range (outside the
router's DHCP pool if you can):

```bash
sudo nmcli con mod "Wired connection 1" ipv4.addresses <fixed-ip>/24
sudo nmcli device reapply eth0
ip -4 addr show eth0    # the fixed address plus the DHCP one
```

The mDNS name is set with `sudo hostnamectl set-hostname <name>` plus the `127.0.1.1` line in `/etc/hosts`.

## Head firmware (StackChan CoreS3)

Requirements: VS Code with the PlatformIO extension, or the `pio` CLI. PlatformIO downloads the pinned toolchain
and libraries itself.

```bash
cd stackchan-firmware
cp include/secrets.example.h include/secrets.h      # then edit it (below)
pio run -e cores3                                   # build
pio run -e cores3 -t upload                         # flash over USB (use the body's USB-C port)
pio device monitor -e cores3                        # serial log
pio test -e native                                  # host unit tests, no hardware needed
```

`include/secrets.h` (gitignored):

```cpp
#define WIFI_SSID "your-network"
#define WIFI_PASSWORD "your-password"
#define WIFI_STATIC_IP ""          // optional fixed address, e.g. "<head-ip>"; "" = DHCP
#define WIFI_GATEWAY   ""          // the router, needed with a fixed address
#define WIFI_NETMASK   "255.255.255.0"
#define WIFI_DNS       ""          // "" = the gateway
#define WIFI_NETWORKS \
    {"OtherWiFi", "other-password"},  // optional: more networks for another place
#define WIFI_STATIC_IPS \
    {"OtherWiFi", "<head-ip-2>", "<router-2>", "255.255.255.0", ""},  // optional, as on the body
#define PI_HOST "<pi-hostname>.local"   // or the Pi's IP address
#define PI_PORT 8765
#define OTA_PASSWORD "your-ota-password"
```

Normal uploads do not erase NVS and keep the factory servo calibration. Pins, rates and limits are in
`include/Config.h`.

**Over Wi-Fi (OTA)**, after one USB flash with `OTA_PASSWORD` set:

```bash
STACKCHAN_OTA_HOST=<ip-from-screen> STACKCHAN_OTA_PASSWORD=<password> pio run -e cores3_ota -t upload
```

**The head's device console** (`https://<stackchan-ip>/`, the robot login) works without the Pi: device identity,
firmware, Wi-Fi, IP, signal, the Pi link, owner, pose, servos, face, memory; *Follow people*
and where faces are, a live radar plot, the radar calibration in use, head buttons (back to following, look ahead,
self-test, fall asleep), its *Network* page, and links to the body's page and the panel. The head has no setup
access point yet: at a place with no saved network, add it beforehand.

## Body firmware (ESP32-P4X)

The body is the ESP32-P4X-Function-EV-Board v1.6 with its 7" screen (chip revision v3.x). Power the board and the
LCD adapter from separate USB supplies. Requires PlatformIO Core 6.2.x (see [PlatformIO versions](#platformio-versions)).
The head is usually on USB too, so always name the port:

```bash
cd p4-body-firmware
python3 tools/list_p4_ports.py                                 # which port is the P4
pio run -e esp32-p4x-evboard                                   # build
pio run -e esp32-p4x-evboard -t upload --upload-port <port>    # flash (the chip revision is checked first)
pio device monitor -e esp32-p4x-evboard --port <port>
pio test -e native                                             # BodyModel tests, no hardware needed
```

If the board keeps rebooting into "waiting for download", press its RST button. Config: `include/Config.h`; Wi-Fi
and the Pi address are set on the device.

**First boot, Wi-Fi.** No Wi-Fi credentials go into the build. With no saved network the body opens its own access
point `StackChan-Body-XXXX` and shows the name and password on screen (0–9 and A–F only: a round character is
always zero). Join it; the setup page opens by itself (otherwise `http://192.168.4.1/`). Pick your network and save:
the body restarts and joins it, and falls back to the access point when no saved network is in range. Then set the
Pi address in the device console at `https://stackchan-body-xxxx.local/`. Full checklist:
[HARDWARE.md](HARDWARE.md#body-display-bring-up-checklist-slice-d).

**Device console** (`https://<body-ip>/`): status (network, Pi link, emotion, fps, radar bridge, memory), the
**Pi address** and port (applied at once), **rotation** (0/90 = landscape/portrait, 180/270 upside down; applied
after a restart), brightness, status bar, restart, **firmware update** and **log** (the last 16 KB, refreshed
every 3 s; also `/api/log`).

**Over Wi-Fi (OTA).** With an `OTA_PASSWORD` in `include/secrets.h` (copy `secrets.example.h`; the head's password
works too):

```bash
tools/body_ota.sh <body-address>      # builds, uploads, waits until the body is back
```

Or on the body's page: *Firmware update*, choose `.pio/build/esp32-p4x-evboard/firmware.bin`, the password,
*Install firmware*. The new firmware goes into the second app slot and must reach Wi-Fi within 90 s, or the body
goes back to the previous one. A wrong password is refused (the next try waits a few seconds); a firmware for
another board is refused before anything changes. The screen shows **Updating firmware** with a progress bar, then
**Update installed** (or **Update failed**, and it carries on). Voice and radar forwarding pause during the upload.
USB is still needed for the bootloader (`CONFIG_BOOTLOADER_*`) and if both slots ever fail. A body with firmware
from before 2026-11-30 may crash during an OTA upload: flash it over USB once.

**Fixed addresses from `secrets.h`**, one line per saved network, so they survive a reflash:

```cpp
#define WIFI_STATIC_IPS \
    {"HomeWiFi",  "<body-ip>",  "<router-ip>", "255.255.255.0", "<router-ip>"}, \
    {"OtherWiFi", "<body-ip-2>", "<router-2>",  "255.255.255.0", ""},
```

Each line is SSID, address, gateway, netmask and DNS (`""` = the gateway; an address of `""` = DHCP). They apply at
every start and win over the Wi-Fi page for those networks. The network must already be saved on the body; an
unknown SSID or an invalid address is skipped with a warning in its log.

## Wi-Fi for several places

The head and the body each keep up to 8 saved networks, in an order you choose, each with its own fixed address or
DHCP. At start-up a device scans, then joins the first network in its list that is in range (one out of range is
tried last, once). Manage the list on each device's **Network** page (`/wifi-setup.html`, the same page on both):
▲ ▼ to reorder (the top one is *preferred*), ✕ to forget, **IP** for the network's address, **Save & Connect** to
add one (it goes to the top and the device restarts to join it).

The head's list starts from its `secrets.h`: `WIFI_SSID` and `WIFI_NETWORKS` are added (at the end, the first
time), and `WIFI_STATIC_IP` / `WIFI_STATIC_IPS` are applied at every start. Give each device a fixed address
outside the router's DHCP pool. An invalid fixed address falls back to DHCP with a warning; an older `secrets.h`
without these lines still builds and uses DHCP.

**Mesh networks:** the head joins the strongest access point of a network, or one pinned on the panel
(*Settings → Head Wi-Fi*; console `wifi head`, `wifi head pin AA:BB:CC:DD:EE:FF|here|auto`). Pinned, it joins that
one whenever it is in range and checks every 10 minutes to go back.

## Logins, HTTPS and pairing (admin)

The everyday side (installing the certificate, logging in) is in the User Manual. Behind it:

- The Pi made its own certificate authority (CA); the panel, the head and the body serve HTTPS with certificates
  from it. It vouches only for private addresses and `.local` names. `companion --web-ca` prints the CA's file and
  fingerprint; `http://<pi-ip>:8080/ca` serves it.
- The first panel password is `web.password` in `config/config.yaml` or `COMPANION_WEB__PASSWORD`, or, when neither
  is set, made at the first start and printed once in the log (`a password was made: …`). Sessions are cookies,
  30 days; 5 wrong passwords lock a page for 30 s.
- **Pairing:** a device with new firmware asks the Pi to pair, with a six-digit code on both screens; once accepted
  it talks to the Pi over TLS with its own client certificate, and only paired devices get the camera key and the
  login settings. Console `pair` lists requests, codes and paired devices. Pair at home, not on an untrusted network.
- **Updating devices with older firmware:** set `stackchan.allow_plain: true` in `config.yaml` while you update
  them, then back to `false`.
- **The camera key:** both cameras answer only requests with `X-Camera-Key`, a key the Pi makes once
  (`state/secrets.json`) and sends to paired devices; browsers never see it (the panel's live views are relayed
  by the Pi).

**A forgotten password**, on the Pi:

```bash
systemctl --user stop companion
~/JFG3rd-AI-Companion/pi-companion/.venv/bin/companion --reset-web-password
systemctl --user start companion   # back to web.password / COMPANION_WEB__PASSWORD (or a new one in the log)
```

On the head or the body, their **OTA password** (from their `secrets.h`) always logs in on their own page, also
before they are paired.

## Web pages and network ports

Every page is local-network only. The phone or computer must be on the robot's Wi-Fi (not a guest network such as
eduroam).

| Page | Address | Runs on | Login | What it is for |
|---|---|---|---|---|
| **Control panel** | `https://<pi-ip>:8443/` (`http://<pi-ip>:8080/` redirects) | the Pi | the robot login | Everything: talk, looks, head, cameras, radar, settings, logs, console |
| **Workspace** | `https://<pi-ip>:8443/workspace` | the Pi | the robot login | Write to the robot with text, pictures and documents; the archive |
| **Body device console** | `https://<body-ip>/` | the body | the robot login (firmware update: also the OTA password) | Status, Pi host, orientation, brightness, status bar, restart, firmware update, log |
| **Body Wi-Fi setup** | `https://<body-ip>/wifi-setup.html`; in setup mode `http://192.168.4.1/` on `StackChan-Body-XXXX` | the body | the robot login (setup mode: the password on its screen) | Saved networks, order, fixed addresses, access-point mode |
| **Head device console** | `https://<head-ip>/` | the head | the robot login | Status, Follow people, radar plot, calibration in use, head buttons |
| **Head Wi-Fi setup** | `https://<head-ip>/wifi-setup.html` | the head | the robot login | The same page as the body's |

Machine interfaces:

| Interface | Address | Used by |
|---|---|---|
| Device link | `wss://<pi-ip>:8766/stackchan` (paired, client certificate); `ws://<pi-ip>:8765/stackchan` (pairing, simulators) | Head and body ([PROTOCOL.md](PROTOCOL.md)) |
| Control panel channel | `wss://<pi-ip>:8443/ws` | The panel page (the login cookie) |
| Robot CA | `http://<pi-ip>:8080/ca` | Installing the robot's certificate |
| Audio | `/audio` WebSocket on the Pi | Speech to the body's speaker, the body's mic to the Pi |
| Cards | `GET /card/<token>` on the Pi | Weather, clock, warning and reminder cards, drawn at the body's size |
| Body console API | `https://<body-ip>/api/status`, `GET/PUT /api/settings`, `/api/network`, `POST /reboot` | The console page; `body rotate` |
| Head status API | `https://<stackchan-ip>/api/status` | The head's page (also `cpu`, `selftest_miss_deg`, `crash_dump`) |
| Radar link | UDP broadcast to port 8766 (head → body), UDP to 8767 (body → head) | Radar frames ([PROTOCOL.md](PROTOCOL.md#device-to-device-radar-link-udp-not-the-pi)) |
| Head OTA | TCP 3232 on `<stackchan-ip>` | `pio run -e cores3_ota -t upload` |
| Body OTA | `https://<body>/api/ota` | `tools/body_ota.sh`, or the body's page |
| Body log | `https://<body>/api/log` | The body's page; the panel's *Logs* page |
| Head log | `https://<stackchan-ip>/api/log` (the login, or `X-OTA-Password`) | The panel's *Logs* page; last 32 KB, `X-Uptime-Ms` = the head's clock |

## Console

The same commands work in the terminal (the companion run by hand) and on the panel's *Console* page. `help`,
`Hilfe` or `?` lists every command; `help WORD` only those with that word (`help voice`, `help timer`). Every panel
button that runs a command shows it in its tooltip.

```
status | devices | diag | latency
ping [head|body|all]   round-trip time (default: head)
look 0.3 -0.1          gaze target, -1..1           -> MANUAL_GAZE
head 15 8 0.4          yaw°, pitch°, speed 0..1     -> MANUAL_HEAD
auto                   back to AUTO_TRACK
selftest               slow servo test
still on|off           hold the head still
emotion happy 0.8      emotion on every device; angry >= 0.85 adds a tantrum
gesture NAME [I]       tantrum, thinking, nod, shake, tilt, recoil, lean_in, look_away
body show Hello!       text card on the body; body clear | status | rotate 0|90|180|270
face …                 face shape|hair|nose|color|hair-color|lashes|lips|width|height|size|shell|accent|reset
body …                 body figure|outfit|top|bottom|scale|shift|look reset;
                       body torso_length|torso_width|leg_length|leg_width|hip_width PCT (the proportions)
body captions on|off   captions; body captions style plain|comic; body statusbar LAYOUT
radar cal start 100    radar calibration (then radar cal go|retry|save|cancel); radar cal set x|y|height|sign|aim;
                       radar cal reset; radar where [en|de]
say Hello! | voice     speak on the body; voice list|try|use|pitch|speed|reset; voice stop
volume 60              volume max 60 (the speaker maximum)
listen [mode|reply …]  tap|wake|always; replies off|echo|canned|claude; listen model|engine|phrase|train|touch|followup|log|record;
                       listen hear [en|de] TEXT (typed text answered as if heard)
claude …               key, test, model, mode haiku|auto|fixed, search, smalltalk, emotions, forget, ask TEXT
profile …              name|languages|about TEXT; place add|set|here|remove; note add|edit|remove
cost …                 credit USD|off; budget day|month USD|off; limit haiku|simple; warn USD; body always|low|off
archive …              on|off, keep DAYS, search, delete ID, clear
weather [card|full]    the weather; weather keep MIN; weather warnings …; quiet HH:MM HH:MM; clock [full]
timer | remind …       timers, alarms, reminders (remind add|cancel|done|snooze|card|say)
camera …               camera what|scan|snap|size|countdown; camera head see|snap
vision                 eye contact: vision faces on|off; vision fov
track on|off           follow the nearest person; track faces above|level|below|CM
wifi head [pin …]      the head's access point
pair                   pairing requests and paired devices
quit
```

## Simulator and development

No hardware? Run the companion with simulated devices:

```bash
cd pi-companion && python3 -m venv .venv && .venv/bin/pip install -e '.[dev]'
.venv/bin/companion                                         # terminal 1
.venv/bin/python ../tools/fake_stackchan.py --scenario walk  # terminal 2: simulated head
.venv/bin/python ../tools/fake_body.py --touch-every 3       # terminal 3: simulated body display
```

Both connect to the same server; `devices` lists them.

- **VS Code** tasks (`Terminal → Run Task`): firmware build, upload, monitor, native tests, OTA and clean; Pi
  backend, simulator, tests, deploy and log tailing. Recommended extensions are in `.vscode/extensions.json`.
- **PlatformIO** is the only firmware build system; dependencies are pinned in `platformio.ini`.
- **Python checks:** `cd pi-companion && .venv/bin/pytest && .venv/bin/ruff check src tests ../tools`.
- **Face gallery:** `tools/face_gallery.sh` draws every emotion on three looks with the real face code on the Mac
  (`tools/face_gallery/out/index.html`).
- **macOS:** if `pio test -e native` fails with "You have not agreed to the Xcode license agreements", run
  `sudo xcodebuild -license accept` or `DEVELOPER_DIR=/Library/Developer/CommandLineTools pio test -e native`.

**Repository layout**

```
stackchan-firmware/   PlatformIO project for the head (src/, include/Config.h, lib/<modules>, test/)
p4-body-firmware/     PlatformIO/ESP-IDF project for the body display (src/, components/, lib/BodyModel, web/)
pi-companion/         Python package `companion` (src/), config/, tests/
shared/protocol/      JSON Schemas + example messages (the protocol contract)
shared/firmware/      C++ libraries shared by the head and the body (Protocol, Timing)
shared/web/           pages shared by both devices (wifi-setup.html)
tools/                simulators, deploy, setup, OTA and model download scripts
docs/                 plan/ (master plan, M1 brief), diagrams/, wiring/, screenshots/
```

## Bring-up order

1. Flash the head over USB; the display is stable and the boot log has no assertion or reset loop.
2. Confirm Wi-Fi and open the head's device console.
3. Start the Pi backend and confirm `Pi link: Connected`.
4. With power off, wire the LD2450 using [HARDWARE.md](HARDWARE.md): to the body display's J1 header (recommended:
   no cable through the head's joints), otherwise to the head's PORT.C. Mount it **upright**, antennas facing the user.
5. Power the radar and check for `RADAR OK` and rising valid-frame counts.
6. Test servo directions with `head` commands, fingers clear.
7. Test `look`, `auto`, `selftest` and link recovery.
8. For the body display, follow its checklist in [HARDWARE.md](HARDWARE.md#body-display-bring-up-checklist-slice-d).
9. Pair both devices on the panel; then calibrate the radar (User Manual).

## Tuning and details

- **Homing at start:** after every start the head runs the self-test (centre, left, right, up) and reads its servos
  back; the largest miss is `selftest_miss_deg` in `/api/status` (warned above 4°). Build with
  `-DBOOT_SERVO_SELF_TEST=0` to keep the head limp at start.
- **Lip-sync timing:** `PLAYBACK_DELAY_S` in `pi-companion/src/companion/audio/lipsync.py` (0.2 s).
- **Speech-to-text:** whisper.cpp with 8-bit models and the encoder window cut to the sentence plus 2 s: base
  0.2–0.8 s a sentence on the Pi 5, small 0.7–2.5 s, tiny (the wake check) ~0.3 s; faster-whisper (~3 s) is the
  fallback (`listen engine auto|whisper.cpp|faster-whisper`). A sentence ends after 0.8 s of quiet.
- **Logs page, Sync time:** the head and the body count from their own start; the Pi reads their uptime right before
  their log and moves their lines onto its clock (to within the round trip, shown above the lines). The head keeps
  the last 32 KB of its log, the body 16 KB; both are lost at a restart.
- **Radar calibration by hand:** `radar cal` shows the values; `radar cal set sign -1`, `radar cal set aim 10`
  (degrees), `radar cal set x -15`, `y 4`, `height 12` (cm, the radar seen from the head's turning axis);
  `radar cal reset`. The two walks are fitted as one line and may differ by up to 15°.
- **Body sizes per figure** are kept in `pi-companion/state/looks.json`.

## Watchouts and lessons learned

- **Use the correct Pi address.** Firmware can point to an old Pi address after a network change; a connected
  Wi-Fi status does not mean a connected Pi link. Check `PI_HOST` in `secrets.h` and the Pi address in the body's
  console, or use the Pi's `.local` name.
- **The Pi may have two networks.** Let DHCP supply the default route; a fixed gateway taken along from another
  place leaves the Pi without internet (see *No internet on the Pi?*).
- **Certificate errors usually mean the Pi clock is wrong** (`certificate verify failed: certificate is not yet
  valid`: once the Pi was in January in September). Fix the clock; never disable TLS verification or use insecure
  `pip` options.
- **SSH prompts may be hidden.** If a tool-created SSH terminal is not visible, run the command in a visible
  terminal. Type passwords into the terminal; never commit or paste them into files.
- **Do not erase flash casually.** Never `pio run -t erase`, and no full erase in M5Burner: it removes NVS,
  including the factory servo zero values. Normal uploads and OTA are safe.
- **The head's web server must start after Wi-Fi.** Starting it earlier caused a FreeRTOS `xQueueSemaphoreTake`
  assertion and a reboot loop; it starts lazily after Wi-Fi is up.
- **The radar cable is not colour-compatible.** The LD2450's supplied cable: black = 5 V, red = radar RX, white =
  radar TX, yellow = GND. Connect by function using the [wire-by-wire table](HARDWARE.md#wire-by-wire-mapping).
  On the head's PORT.C use a [Seeed Studio Grove cable](HARDWARE.md#recommended-cable-seeed-studio-grove); on the
  body's J1 header the supplied cable plugs in directly.
- **Core 0 on the head is the busy one** (Wi-Fi, network, screen). The camera and live-view senders run on core 1;
  `/api/status` `cpu` shows each core's idle share and the busiest tasks.

## PlatformIO versions

Both firmwares use PlatformIO Core **6.2.0** and the same pioarduino platform, **55.03.313** (Arduino 3.3.13 for the
head, ESP-IDF 5.5.6 for the body), since 2026-12-06. Keep the Core and the platform moving together: a platform
release names the Core it needs (`engines` in its `platform.json`) and brings its own SCons. An older pair (Core
6.2.0 with platform 55.03.39) swapped SCons during every ESP-IDF build and failed with
`No module named 'SCons.Tool.FortranCommon'`.

To update: check the latest stable Core (`pip index versions platformio`) and the latest stable pioarduino release
(github.com/pioarduino/platform-espressif32/releases), change `platform =` in both `platformio.ini`, upgrade the Core
with `~/.platformio/penv/bin/python -m pip install --upgrade "platformio==<version>"`, then build every environment
and run the native tests. If a new toolchain installs with `Directory not empty` and the link then fails with
`cannot find -lm`, move `~/.platformio/packages/toolchain-xtensa-esp-elf` (or `toolchain-riscv32-esp`) and the same
folder under `~/.platformio/tools/` out of the way and build again.

**Then take a picture with the body camera** (*Take photo* on the Camera card): an ESP-IDF update can break the
camera without any build error. ESP-IDF 5.5.6 changed the camera interface's colour conversion, and esp_video 2.3.0
then failed every picture (`failed to configure format conversion`); esp_video 2.6.0 fixed it. esp_video,
esp_cam_sensor and esp_ipa move together (`p4-body-firmware/src/idf_component.yml`); after changing them run
`pio run -t clean` once, or a stale build cache misses new include paths (`esp_flash_encrypt.h: No such file`).
The 61.x line (Arduino 4 / ESP-IDF 6, mbedtls 4) is a separate migration: the login and certificate code uses
mbedtls 3 functions.

## Pi software cleanup

Do not remove Raspberry Pi packages or services until their purpose is known. Inventory first:

```bash
systemctl --type=service --state=running
systemctl list-unit-files --state=enabled
ps aux --sort=-%mem | head -30
docker ps -a
```

The only project process is `pi-companion -> .venv/bin/companion`. Keep networking, SSH, time synchronization,
Docker and the Raspberry Pi hardware services.
