# JFG3rd-AI-Companion User Manual

This manual covers the robot as of 2026-12-02: the StackChan head (M5Stack CoreS3), the ESP32-P4X body
display and the companion on a Raspberry Pi 5, which listens, speaks and talks with Claude.

**In short, what you can do with it:** tap its head (or say "Hey Robot") and talk to it in English or German.
It answers with Claude, knows who you are and where it is, remembers what you tell it ("remember that ..."),
looks up the weather and the web, shows a weather card or a clock with this month's calendar on its body
(tap it or say "thanks" to close it), and obeys voice commands (stop, privacy on, follow me, louder, quieter,
what time is it). Its head follows you with the radar, and its face shows how it feels. Everything is set up on
the Companion Control panel in a browser, including the Claude API key, your profile, the costs and budgets,
the voices and the body's status bar.

## Current State

Verified on the working unit:

- CoreS3 firmware builds and flashes over USB.
- StackChan boots without the reboot loop caused by the early web-server start.
- Wi-Fi connects and the device portal is available.
- Raspberry Pi WebSocket connectivity works.
- Servo zero calibration survives normal firmware uploads; head direction signs are verified.
- The face (emotions, blinking, looks), the tantrum and thinking gestures, and head OTA.
- The body display (ESP32-P4X, Milestone 1.2): body, emotions, cards, touch, keys, looks, landscape and
  portrait, and the radar on its J1 header forwarded to the head.
- The companion as a service on the Raspberry Pi, with both devices connected by the Pi's name.
- The radar mounted upright, ownership and self-test, diagnostics under load and link resilience.
- Following people (Milestone 2): the head follows the nearest person; turning it on takes the head back
  from manual control.
- The robot speaks (Milestone 4 slice A): Piper voices on the Pi, played on the body's speaker, a voice per
  look, lip-sync on the head.
- The body's full-screen menu, and firmware updates over Wi-Fi for the head and the body.
- The living face (Milestone 3): springs, per-eye blinks, idle drowsiness and sleep, drawing in its own task.
- The head's own web page, the body's, and the control panel, linked to each other.
- Listening (Milestone 4 slice B): tap to talk on the head or the body, the trained wake phrase "Hey Robot",
  or always; speech-to-text in English and German (whisper.cpp, ~0.5 s a sentence); privacy stops all listening.
- Answers, voice commands and captions under the body (Milestone 4 slice C).
- Claude (Milestones 5/6, first part): answers by voice with the API key from the panel; your profile, places
  and notes; the weather and web search; the weather card and the clock card on the body; costs, credit and
  budgets on the panel and the body's status bar; status bar layouts.

Not yet completed:

- Bring-up step 11 (several people) and step 15 (battery current).
- The radar calibration by walking a line, on the unit with the upright radar (built and tested in the
  simulator).
- The full on-robot checks of following people.
- The head's own Wi-Fi setup without a known network (an access-point fallback, Milestone 1.1).
- Speaking while Claude still writes (answers start only when the whole answer is written, about 3–8 s).
- An archive of answers and a workspace page; emotions from Claude's answers; interrupting it by voice.

## Network Layout

Use the addresses assigned by your own network. Do not publish them in the
repository.

| Device | Address | Purpose |
|---|---|---|
| StackChan (head) | `<stackchan-ip>` | Firmware, status portal, WebSocket client |
| Body display (ESP32-P4X) | `<body-ip>`, or `stackchan-body-xxxx.local` | Firmware, device console, WebSocket client, radar bridge |
| Raspberry Pi | `<pi-ip>` | Companion: device server (port 8765) and control panel (port 8080) |
| Pi home network | `<home-network>` | Pi internet access |
| Pi home gateway | `<home-gateway>` | Internet default route |

The head, the body and the Pi must be able to reach each other on the private
device LAN. The Pi's default route should remain on its normal home network
unless the network is deliberately reconfigured.

**Where to find the addresses:** the head's status screen (tap its face) and
the body's status bar show their IPs; the body also answers as
`stackchan-body-xxxx.local` (the name is in its boot log and on its console
page). The Pi address is the one you gave it on the device LAN.

**Which companion the devices use:** both connect to
`ws://<pi-ip>:8765/stackchan`. The head takes the address from `PI_HOST` /
`PI_PORT` in `stackchan-firmware/include/secrets.h` (reflash to change it);
the body from its device console (*Pi host*, applied at once). During
development the companion may run on a laptop instead of the Pi; then that
laptop's address goes in both places.

## Web Pages and Network Ports

Every page is local-network only; nothing is on the internet. **Your phone or computer must be on the
robot's Wi-Fi** (the router the devices use), not a guest network like eduroam, or none of them answers.
The three main pages link to each other: the head's and the body's pages have **Head · Body · Control panel**
at the top, the control panel links to both devices' pages under its header.

| Page | Address | Runs on | Login | What it is for |
|---|---|---|---|---|
| **Control panel** (everything) | `https://<pi-ip>:8443/` (`http://<pi-ip>:8080/` redirects there) | the Pi (companion) | the robot login (see [Logins, HTTPS and pairing](#logins-https-and-pairing)) | Emotions, gestures, head (sliders, gaze pad, self-test, follow people), face and body looks, body cards and orientation, radar calibration, live state, radar plot, console |
| **Body device console** | `https://<body-ip>/` (`http://` redirects there) | the body display | the robot login (firmware update: also the OTA password) | Status (network, Pi link, emotion, fps, radar bridge, memory), Pi host and port, orientation, brightness, status bar, restart, **firmware update**, **log** |
| **Body Wi-Fi setup** | `https://<body-ip>/wifi-setup.html`; in setup mode `http://192.168.4.1/` on the body's own network `StackChan-Body-XXXX` | the body display | the robot login (setup mode: the Wi-Fi password shown on the body's screen, then the robot login) | The saved networks in the preferred order (▲ ▼, forget, in range), add a network, access-point mode, per-network fixed address |
| **Head Wi-Fi setup** | `https://<head-ip>/wifi-setup.html` (the *Network* link on the head's page) | the head | the robot login | The same page as the body's: saved networks in the preferred order, add, forget, per-network fixed address |
| **Head device console** | `https://<head-ip>/` (`http://` redirects there) | the head | the robot login | Works without the Pi: status (network, Pi link, owner, pose, servos, face, memory), **Follow people** on/off and where faces are, a live radar plot in the robot's directions with the person it attends to, the radar calibration in use, head buttons (back to following, look straight ahead, self-test) |

Machine interfaces (for tools and scripts, not browsers):

| Interface | Address | Used by |
|---|---|---|
| Device link | `wss://<pi-ip>:8766/stackchan` (paired devices, with their certificate); `ws://<pi-ip>:8765/stackchan` (pairing, the simulators on the Pi) | Head and body connect here (protocol v1, [PROTOCOL.md](PROTOCOL.md)) |
| Control panel channel | `wss://<pi-ip>:8443/ws` | The control panel page (the login cookie) |
| Robot CA | `http://<pi-ip>:8080/ca` | Installing the robot's certificate on a computer or phone |
| Body console API | `http://<body-ip>/api/status`, `GET/PUT /api/settings`, `/api/network`, `POST /reboot` | The console page; the companion's `body rotate` |
| Head status API | `http://<stackchan-ip>/api/status` | The head portal page |
| Radar link | UDP broadcast to port 8766 (head → body), UDP to port 8767 (body → head) | Radar frames from the body to the head ([PROTOCOL.md](PROTOCOL.md#device-to-device-radar-link-udp-not-the-pi)) |
| Head OTA | TCP port 3232 on `<stackchan-ip>` | `pio run -e cores3_ota -t upload` (password `OTA_PASSWORD` in `secrets.h`) |
| Body OTA | `https://<body>/api/ota` | `tools/body_ota.sh <body>` or the body's page (password `OTA_PASSWORD` in `p4-body-firmware/include/secrets.h`) |
| Body log | `http://<body>/api/log` | The body's page, *Log*; the panel's *Logs* page |
| Head log | `https://<stackchan-ip>/api/log` (the login, or the header `X-OTA-Password`) | The panel's *Logs* page; the last 32 KB, `X-Uptime-Ms` = the head's clock when read |

## Logins, HTTPS and pairing

*Since 2026-12-05 (M1.4).* The control panel, the head's page and the body's page share **one login**: log in on
any one of them and the other two open without asking again. All three use HTTPS with certificates from the
robot's own certificate authority (CA), which the Pi made for itself; nothing goes through the internet.

**Once per computer or phone: trust the robot's certificate.** Open `http://<pi-ip>:8080/ca` (plain http, on
purpose) and compare the SHA-256 fingerprint shown there with the one on the control panel (*Settings → Login &
security*) or on the body's page. Then:

- **iPhone / iPad:** *Download the profile* → *Allow*, then *Settings → Profile Downloaded → Install*, then
  *Settings → General → About → Certificate Trust Settings*: switch on *JFG3rd Robot CA*.
- **Mac:** *Download the certificate*, open it (Keychain Access, *login*), double-click *JFG3rd Robot CA* → *Trust* →
  *Always Trust*. Firefox has its own list (Settings → Certificates → Import).

The CA can only vouch for private network addresses and `.local` names, never for other websites. Without it
installed, the pages still work but the browser warns each time.

**Logging in.** Every page without a valid login shows the login page. Before showing the form it quickly asks
the other two pages whether you are already logged in there (in the same browser) and, if so, lets you straight
in. The links between the pages (*Head · Body · Control panel*) carry the login along.

- The password is the panel password you had (`web.password` / `COMPANION_WEB__PASSWORD`); change it on the
  panel: *Settings → Login & security*. The change reaches the head and the body at once.
- A login lasts 30 days. *Log out* (each page's menu) ends it on that page; **Log out everywhere** (panel,
  *Login & security*) ends every login on all three pages, on every computer and phone.
- After 5 wrong passwords a page waits 30 seconds.
- The head's and the body's pages work without the Pi too: they check the password themselves.

**Pairing the head and the body (once each).** A device with new firmware asks the Pi to pair: its screen shows
a **six-digit code** (the head on its status screen, the body under its figure), and the panel shows *“Body wants
to join … code 482 913”* (also as a red pill in the menu). Accept only if the codes match. Afterwards the device
talks to the Pi over TLS with its own certificate, and only paired devices get the camera key and the login
settings. *Forget* (panel) or *Forget the Pi* (the device's page) undoes it; the device then asks again. Pair at
home, not on a network you do not trust.

**A forgotten password.** On the Pi (over SSH):

```bash
systemctl --user stop companion
~/JFG3rd-AI-Companion/pi-companion/.venv/bin/companion --reset-web-password
systemctl --user start companion   # back to web.password / COMPANION_WEB__PASSWORD (or a new one in the log)
```

On the head or the body, their **OTA password** (from their `secrets.h`) always logs in on their own page,
also before they are paired.

**Updating devices that still have older firmware:** set `stackchan.allow_plain: true` in
`pi-companion/config/config.yaml` while you update them (they keep working, without secrets), then back to
`false`. Console on the Pi: `pair` (requests, codes, paired devices), `companion --web-ca` (the CA's file and
fingerprint).

## First-Time Pi Setup

The Pi must have internet access temporarily to download Python packages.
Its system clock must also be correct or HTTPS certificate checks will fail.

### Check the Pi clock and routes

From a Mac terminal:

```bash
ssh <pi-user>@<pi-ip>
```

On the Pi:

```bash
date
ip route
```

The date must be current. The normal default route should use the home router:

```text
default via <home-gateway>
```

If the Pi clock is wrong, enable time synchronization:

```bash
sudo timedatectl set-ntp true
sudo systemctl restart systemd-timesyncd
date
```

If NTP cannot reach the internet, set the time temporarily from the Mac:

```bash
exit
ssh -t <pi-user>@<pi-ip> \
"sudo date -u -s '$(date -u '+%Y-%m-%d %H:%M:%S')'"
```

### Deploy and install

From the repository root on the Mac:

```bash
tools/deploy_pi.sh <pi-user>@<pi-ip> JFG3rd-AI-Companion
ssh -t <pi-user>@<pi-ip> \
  'cd ~/JFG3rd-AI-Companion && tools/pi_setup.sh'
```

Tested on a Raspberry Pi 5 (8 GB) with Debian 13 (trixie) and Python 3.13, in a Pironman 5 case
(reinstalled from scratch on 2026-11-29 with these steps). For a robot that runs on its own, use
`tools/pi_setup.sh --service` below instead: it also creates the control-panel password.

The setup also installs the font for the body's cards (`tools/get_fonts.sh`, DejaVu Sans with umlauts, no root
needed). For speaking and listening, once on the Pi:

```bash
cd ~/JFG3rd-AI-Companion/pi-companion && .venv/bin/pip install -e '.[voice,listen]' && cd ..
tools/get_voices.sh && tools/get_stt_models.sh && tools/get_wake_models.sh
```

Then open the control panel, enter the Claude API key on the *Claude* card and fill in the *Profile* card
(see *Talking with Claude*).

The setup creates `pi-companion/.venv` on the Pi. Do not try to activate the
Mac path from the Pi, and do not expect the Pi virtual environment to exist on
the Mac.

### Start the backend at boot (recommended)

```bash
ssh -t <pi-user>@<pi-ip> \
  'cd ~/JFG3rd-AI-Companion && tools/pi_setup.sh --service'
```

This installs a systemd user service (`tools/companion.service`) that starts the companion at boot, without
a login, and restarts it if it stops. The first run creates the control-panel password, prints it once and
keeps it in `~/.config/companion.env` on the Pi (readable only by you). To change it, edit that file and
restart the service. Day to day:

```bash
systemctl --user status companion     # running? (shows the last log lines)
systemctl --user restart companion    # after a deploy
tail -f ~/JFG3rd-AI-Companion/pi-companion/logs/companion.log   # the full log
```

`journalctl --user -u companion` only works where the journal is kept on disk; the log file always does.

**The head's power** (2026-12-06, after it lost power twice on a USB charger): the head reports its USB
input, its battery and charging every 5 s. The Pi writes one reading a minute to
`pi-companion/logs/head_power.csv` (the previous file kept as `head_power.csv.1` from 1 MB on). It logs a
warning when the USB input sags below 4.2 V or goes away, and the last reading whenever the head drops
off, so a power cut shows what the supply did just before. The cable goes into the StackChan's foot, which
passes the power on: from a 5.1 V supply the head reads 4.5–4.7 V, which is normal. Without USB the base's
battery carries the head (about 270 mA); `base_ma` is positive while it discharges.

**When the head loses its power, the robot tells you.** If the USB input stays gone for a minute (a plug
swap or a charger renegotiating is shorter), it says *"My power is off. I'm running on battery. Please
check my charger."* (in German if you last spoke German) and the body's status bar shows **On battery**
with the battery voltage in red, in place of the Claude cost. When the battery is nearly empty (below
3.55 V) it says so once more; when the power is back, *"My power is back. Thank you."* Each is said once
per outage. With the body muted you see only the status bar.
After a restart the log also says why (`the head restarted: ...`), with the crash dump if a crash caused
it; the head erases the dump once read, so it is reported only once.

**No internet on the Pi?** Check its default route (`ip route`). A fixed gateway from another network wins
over the one DHCP offers, so the Pi can't get out. Let DHCP supply it:
`sudo nmcli con mod "Wired connection 1" ipv4.gateway "" ipv4.dns ""` and
`sudo nmcli device reapply eth0` (check the profile name with `nmcli con show`). To install without internet,
download the packages on the Mac for the Pi and point pip at them:

```bash
pi-companion/.venv/bin/python -m pip download -d wheels --only-binary=:all: --python-version 3.13 \
  --implementation cp --abi cp313 --platform manylinux_2_17_aarch64 --platform manylinux2014_aarch64 \
  --platform manylinux_2_28_aarch64 --platform any \
  "websockets>=14,<17" "PyYAML>=6.0" pytest pytest-asyncio jsonschema ruff "setuptools>=77" pip
rsync -a wheels/ <pi-user>@<pi-ip>:wheels/
ssh -t <pi-user>@<pi-ip> 'cd ~/JFG3rd-AI-Companion && PIP_NO_INDEX=1 PIP_FIND_LINKS=$HOME/wheels tools/pi_setup.sh'
```

Use the Pi's Python version (`python3 --version`) for `--python-version` and `--abi`.

**A fixed Pi address per place.** The Pi can keep one fixed address next to the one DHCP gives it; the
devices and the panel find it by name either way. When the Pi moves to another network, switch the fixed
address to one in that network's range (outside the router's DHCP pool if you can) so its name no longer
advertises an address that doesn't work there:

```bash
sudo nmcli con mod "Wired connection 1" ipv4.addresses <fixed-ip>/24
sudo nmcli device reapply eth0
ip -4 addr show eth0    # the fixed address plus the DHCP one
```

After `tools/deploy_pi.sh`, run `systemctl --user restart companion` on the Pi to pick up the new code.

### Start the backend by hand

For a session with the interactive console, stop the service first
(`systemctl --user stop companion`), then keep this SSH session open:

```bash
ssh -t <pi-user>@<pi-ip> \
  'cd ~/JFG3rd-AI-Companion/pi-companion && .venv/bin/companion'
```

Expected output includes:

```text
pi-companion 0.1.0
waiting for devices on ws://0.0.0.0:8765/stackchan
pi-companion console - type 'help'
```

Available console commands:

```text
status
devices
ping [head|body|all]
diag
look 0.3 -0.1
head 15 8 0.4
auto
selftest
emotion happy 0.8
emotion angry 0.9
gesture tantrum
body show Hello!
body clear
body status
body rotate 90
track on
radar cal start 70
say Hello!
voice
volume 60
latency
quit
```

`help` lists every command, including the face and body looks (`face …`, `body figure …`) and the
radar calibration (`radar cal …`).

`status` shows the head (StackChan) and the body display separately. `emotion` goes to every
connected device; the `body …` commands need the ESP32-P4 body display (or `tools/fake_body.py`).

## Control Panel

The companion serves a control page over HTTPS on port 8443 (port 8080 redirects there):

```text
https://<pi-ip>:8443/
```

Log in with the robot login (see [Logins, HTTPS and pairing](#logins-https-and-pairing)): at first
`web.password` in `pi-companion/config/config.yaml` or the `COMPANION_WEB__PASSWORD` environment variable; if
neither is set, one is made at the first start and printed once in the companion log (`a password was made: …`).
Change it under *Settings → Login & security*.

The menu on the left (on a phone: ☰ at the top) has seven pages; each has its own link (`…:8080/#talk`), and
the panel opens on the page you used last:

- **Home:** the overview (head and body connected, the listening mode and replies, the Claude mode, today's
  cost and the credit left), quick buttons (*Listen now*, *Weather card*, *Clock card*, *New conversation*,
  *Stop talking*) and the last three answers.
- **Talk:** *Listening* and *Claude* (model, which model answers, small talk, web search, how long the
  weather is kept, the last answer).
- **Workspace** (also `…:8080/workspace`): the conversation with Claude to read and write, and the *Archive*
  (see below).
- **Robot:** *Looks*, *Face*, *Body display*, *Voice*, *Emotion* and *Head*.
- **Radar:** the radar view and its calibration.
- **Settings:** the *Claude API key*, *Costs & budgets*, the *Profile*, the body's *status bar* and
  **Head Wi-Fi** (since 2026-12-07): which access point of the network the head is on and its signal. A mesh
  network has several access points with one name; the head joins the strongest unless it is pinned to one.
  *Pin this one* keeps it on the access point it is on now (or type one, `AA:BB:CC:DD:EE:FF`, and *Pin*);
  pinned, it joins that one whenever it is in range, else the strongest, and checks every 10 minutes to go back.
  *Strongest* removes the pin. A change moves the head at once (its link to the Pi drops for a few seconds).
  Also `wifi head` and `wifi head pin AA:BB:CC:DD:EE:FF|here|auto` in the console.
- **Logs** (since 2026-12-07): all the logs in one place. Tick which: *Pi* (the companion's log), *Head* and
  *Body* (their recent log, read from the device), *Head power* (a reading a minute) and *Latency* (the Pi's
  timings: many lines). Choose how many lines, what to show (everything, info and up, warnings and errors,
  errors) and a filter word; *Refresh*, or *every 5 s*.
  - **Sync time** on: one timeline, every line on the Pi's clock. The head and the body count from their own
    start; the Pi reads how long each has run right before its log, so it knows when it started and moves its
    lines onto the Pi's clock (to within the round trip, shown above the lines, e.g. ±25 ms). The Pi's own
    files are converted too (its log is in local time, the timings in UTC). Click a line and the Δ column shows
    the time from it to every other line (click it again to clear): e.g. how long after a camera start the head
    dropped off. The line above the logs says when each device started.
  - **Sync time** off: each log in its own pane with its own clock (the devices as time since they started).
  - The head keeps the last 32 KB of its log (since its firmware of 2026-12-07), the body the last 16 KB; both
    are lost at a restart (what the head kept from a crash comes with the Pi's log: *the head restarted: …*).
- **Console:** any terminal command, with a log of results. `help` (or `Hilfe`) lists every command;
  `help WORD` only those with that word, e.g. `help voice`, `help timer`.

Every button and control on the panel explains itself: hold the mouse over it. A button that runs a console
command also shows that command, so the same can be typed (or scripted) later.

Below the pages, the menu has the robot's quick controls: the volume, *Mute*, *Privacy*, the camera buttons,
**Head still** (since 2026-12-07: red *✋ Head still: on* while the head holds still; nothing moves it then:
no following, eye contact, gestures, speaking nods, manual moves, self-test or homing; the eyes still move;
saved on the head, and after a restart it stays where it rests, unpowered, until released; also in the body's
menu, `still on|off`, and by voice: "hold still", "stop moving", "don't move" / "you can move again")
and **Follow people**: it shows whether the head turns to the nearest person by itself
(*👀 Following: on*) or holds still (*Following: off*); one click switches it (`track on|off`). The same
switch is in the body's menu and on the *Head* card; by voice: "stop tracking me", "track me".

At the bottom of the menu, **Auto · Light · Dark** chooses the colours: Auto follows the computer or phone,
Light and Dark stay as chosen (remembered in this browser). The head's and the body's own pages have the same
choice on their button (it cycles Auto, Light, Dark).

The cards:

- **Emotion:** nine buttons and an intensity slider (sent to the head and the body). *angry* at 0.85 or
  more also plays the tantrum.
- **Gesture:** *Tantrum* (asks first: the head shakes, then looks all the way up at the ceiling; hold the
  StackChan) and *Small tantrum* (about half as far: 10° shakes, 25° up instead of 18° and 45°): the body's
  arms jerk up and its heart flashes red. The gesture buttons work at any time (*Head control enabled* locks
  only the sliders, *Auto* and *Self-test*). *Thinking*: the head turns about 15° toward its eyes, up and to its left, then back. The
  *thinking* emotion does this too. *Nod*, *Shake*, and (2026-12-07) *Tilt* (a slow small turn to one
  side and up, "hm?"; the *curious* emotion does it too), *Recoil* (a quick pull back, startled; the
  *surprised* emotion and a poke that wakes it do it too), *Lean in* (a slow dip toward you, held) and
  *Look away* (it looks aside a moment, then back at you). While it speaks it sometimes looks aside as it
  starts an answer, as people do, then back at you.
- **Head:** tick *Head control enabled* first (the servos move: hold the StackChan). Then yaw, pitch and speed
  sliders, *Neutral*, *Auto (release)*, *Self-test* and a gaze pad (click or drag to look there).
  **Homing at start** (since 2026-12-07): after every start the head runs the self-test by itself: it glides from
  wherever it rests to the centre, looks left, right and up, then goes back to what it was doing. After each step it
  reads its servos back; the largest miss is in the head's `/api/status` (`selftest_miss_deg`, warned in its log
  above 4°). To keep the head limp at start instead, build with `-DBOOT_SERVO_SELF_TEST=0`.
  **Follow people** on/off and where faces are.
- **Body display:** show a text card, clear it, and see screen, emotion, privacy, speaker volume and mute,
  last touch and key.
  **Orientation** (landscape or portrait, also upside down) is saved on the body, which restarts to apply it
  and is back in about 10 s. The same works in the terminal: `body rotate 0|90|180|270`.
- **Radar:** a top view of the targets the head reports, and the calibration: Start, the line's distance and
  the ruler values; while it runs, the raw view with your path and the fitted line.
- **Voice:** the voice per language, Preview, pitch and speed.
- **Console:** any terminal command, with a log of results.

The page is for the local network only. Keep the password out of the repository.

## Firmware Setup

From the Mac repository root:

```bash
cd /path/to/JFG3rd-AI-Companion
cp stackchan-firmware/include/secrets.example.h stackchan-firmware/include/secrets.h
```

Edit the gitignored `stackchan-firmware/include/secrets.h` and set:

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

**Several places, one robot.** The head and the body each keep up to 8 saved Wi-Fi networks, in an order
you choose; each network has its own fixed address or DHCP. At start-up a device scans, then joins the
first network in its list that is in range; one that isn't in range is tried last, once. So the order only
matters where several of your networks are in range at once. Manage the list on each device's **Network**
page (`/wifi-setup.html`, the same page on both): ▲ ▼ to reorder (the top one is *preferred*), ✕ to
forget, **IP** for the network's address, **Save & Connect** to add one (it goes to the top and the device
restarts to join it). A new order applies at the next join (restart to apply it now).

The head's list starts from its `secrets.h`: `WIFI_SSID` and the optional `WIFI_NETWORKS` are added to it
(at the end, the first time; a saved network keeps its place), and `WIFI_STATIC_IP` (for `WIFI_SSID`) and
`WIFI_STATIC_IPS` are applied at every start. Everything else is kept from the page. The head has no setup
access point yet: at a place with no saved network, add it beforehand (on the page or in `secrets.h`).

**Fixed addresses.** Give each device a fixed address outside the router's DHCP pool, so the addresses
never move. A fixed address belongs to one saved network (other networks keep their own setting); the
Pi's belongs to its wired profile (see *A fixed Pi address per place*). An invalid fixed address falls back
to DHCP with a warning in the log. An older `secrets.h` without these lines still builds and uses DHCP.

The body can also take its fixed addresses from `p4-body-firmware/include/secrets.h`, one line per
saved network, so they survive a reflash and travel with the firmware:

```cpp
#define WIFI_STATIC_IPS \
    {"HomeWiFi",  "<body-ip>",  "<router-ip>", "255.255.255.0", "<router-ip>"}, \
    {"OtherWiFi", "<body-ip-2>", "<router-2>",  "255.255.255.0", ""},
```

Each line is SSID, address, gateway, netmask and DNS (`""` = the gateway; an address of `""` = DHCP).
They apply at every start, before the body joins, and win over its Wi-Fi setup page for those networks;
other saved networks keep their own setting. The network must already be saved on the body (its password
comes from the setup portal); an unknown SSID or an invalid address is skipped with a warning in its log.

Build and upload over USB:

```bash
pio run -d stackchan-firmware -e cores3
pio run -d stackchan-firmware -e cores3 -t upload
pio device monitor -d stackchan-firmware -e cores3
```

Normal uploads do not erase NVS and preserve the factory servo calibration.

## The Head's Face

**Its look:** the control panel's *Face* card picks the face shape (full screen, oval, round, square), the
hairstyle (none, short, bangs, long, buns, spiky), the nose (button, dot, triangle, round, none), the
colours (skin, background, hair, eyes, pupils, brows/nose/mouth, lips), eyebrows and eyelashes, and has
presets. The body's hands and neck follow the skin colour and its background follows the face's background.
Both devices save the look. In the console: `face shape oval`, `face hair long`, `face color #F2C9A0`,
`face hair-color #5A3825`, `face nose triangle`, `face lashes on`, `face lips #C8506A`, `face reset`.

**Sizes, so head and body match on the real robot:** *Face width* and *Face height* (Face card, 60–100 %
each) shrink the drawn face on the head's screen, towards the bottom edge, where the neck is; *Body size* (Body display card, 70–110 %) resizes the body figure
around its neck, which stays under the head. All default to 95 %. Console: `face width 90`,
`face height 80`, `face size 95` (both), `body scale 95`. Faces start 75 % wide under every figure except
the white robot. *Body position* (same card, 0–40 mm, default 26, `body shift MM`) moves the body left in
landscape so its neck sits under the real head; it is the body's own setting, kept when you choose another look.
**Each body type remembers its own sizes:** set them once with the robot body, once with each person figure;
switching the figure (menu, Looks, console) brings that figure's sizes back, and a face reset keeps them.
The Pi keeps them in `pi-companion/state/looks.json` (never overwritten by a deploy).

**The body's look:** the *Body display* card picks the figure (neutral, feminine, masculine, or **robot**:
a machine with metal plating, a chest panel with the glowing heart, grippers, knee joints and block feet, or
**modern robot**: a white egg on a round base with a teal collar and paddle arms), the outfit
(pants, skirt, dress) and the top and bottom colours; the body saves them. In the console:
`body figure feminine`, `body outfit dress`, `body top #1FA59A`, `body bottom #1FA59A`, `body look reset`.

**Looks:** the *Looks* card sets face and body together in one click: several feminine looks with light,
medium, tan, brown and deep skin tones, different hairstyles and hair colours, a teal scrubs outfit, and the
classic robot (default face, metal robot body) and the white modern robot (a black face screen with glowing
cyan eyes, the white egg body with teal accents).


The head shows a face: it blinks, glances around when idle, follows the gaze (`look`, or the control
panel's gaze pad) with its pupils, and shows emotions (`emotion happy`, or the panel's buttons).

**How the face lives:** the eyes move on springs (a surprise pops open and settles), make tiny
micro-movements, now and then blink one eye a little after the other or wink (happy, curious), and blink
faster when excited, slower when thinking, hardly at all when surprised. Looking at someone for a while, it
glances away briefly and comes back. **Left alone** it gets drowsy after 5 minutes and falls asleep after
15 (eyes nearly shut, the lids slowly breathing); a message from the Pi, a tap on the head or someone
arriving wakes it with a blink and a surprised look. The head's own page has **Fall asleep now** to see it
at once. Only the eyes do this; the head never moves for it.

**Sleepy means still.** While the robot looks sleepy (drowsy or asleep, or when it feels sleepy), the head
stops following people and stays where it is, the eyes rest straight ahead, and the body stops breathing
and its heart stops beating visibly (it only glows, dimly). **Poke either screen** to wake it: the screen
you poked looks surprised at once, the other one a moment later (through the Pi), and after about two
seconds both go back to a neutral look. On the head that first poke only wakes it; poke again for the
status screen.

**Seeing faces without the robot:** `tools/face_gallery.sh` draws every emotion on three looks with the
real face code on the Mac and opens a page of pictures (`tools/face_gallery/out/index.html`).
**Tap the screen** to see the engineering status screen (Wi-Fi, Pi link, radar plot) for 10 s; tap again to
go back. During an OTA update the status screen stays up.

## Following People

With the radar calibrated, the head can follow people by itself: the eyes go to the person first, the head
turns after them, and the eyes recentre. Since 2026-12-06 the eyes take everything up to about 10° to the side
and 7° up or down on their own; the head turns only for more, and starts a third of a second after the eyes. Its
moves ease in and out (no jolt at the start of a turn). It looks at the **nearest person**; someone else takes over only
when clearly nearer for half a second. People who stand still (the radar loses them for moments) keep the
head's attention for a few seconds; steady reflections ("ghosts") are learned and ignored. When everyone
has left, the head waits 10 seconds and eases back to straight ahead.

**It is off until you switch it on**, and the head remembers the setting:
- Control panel, *Head* card: **Follow people**.
- Console: `track on`, `track off`; `track` shows what it is doing.

**Where people's faces are** depends on where the robot stands: *above the robot's eyes* (robot on a table,
people standing or sitting up; the default), *level* or *below* (robot on a shelf). Set it next to the switch
or with `track faces above|level|below`, or in cm (`track faces 20`, `track faces -15`). The head cannot
tilt below level; the eyes look down instead.

`look`, `head`, gestures and the self-test still work while it is on. Switching following on, `auto`, or
60 s without a manual command gives the head back to following. After power-on the head stays limp until following is on **and** someone is in view.

## Making the Robot Speak

The robot speaks through the **body's speaker**. The voices (Piper; English and German) run on the Pi, so
nothing leaves the room. Once, on the Pi (it needs internet for this):

```bash
cd ~/JFG3rd-AI-Companion/pi-companion
.venv/bin/pip install -e '.[voice]'
../tools/get_voices.sh          # all voices, ~1.6 GB into state/voices/, kept across deploys
systemctl --user restart companion
```

Then:
- Control panel, *Voice* card: type a sentence, pick English or Deutsch, **Say it**; **Stop**; the
  speaker volume slider (the body remembers it).
- **Speaker maximum** (since 2026-12-07; *Voice* card, or `volume max 60`): what a volume of 100 % plays at.
  The body's codec distorts above about 60 of its own scale, so 60 is the default: set your volume up to 100 %
  without distortion. Below 100 % the volume spans the 40 dB under the maximum, like a volume knob (50 % is
  20 dB quieter than 100 %); 0 % is silent. Saved on the body.
- Console: `say Hello, I am your companion`, `say de Guten Morgen`, `voice stop`, `volume 60`, `volume max 60`.

**The Pi needs a proper power supply** (the official 27 W, 5 V / 5 A). Speaking keeps all four cores busy;
with a weaker supply the Pi reports under-voltage (`vcgencmd get_throttled` not `0x0`) and can switch off,
and files written shortly before are then lost (2026-10-03: the Python environment and the voices).

**The mouth moves with the voice**: while the body speaks, the head's mouth opens with the loudness of
the speech (louder = wider) and closes between words. It works with every face and look. If the mouth
seems early or late against the sound, the delay is `PLAYBACK_DELAY_S` in
`pi-companion/src/companion/audio/lipsync.py` (0.2 s).

**Choosing the voice.** Each language has its own voice, chosen on the *Voice* card: pick the language,
then a voice from the list (women's voices, men's voices, voices with many speakers, others), **Preview**
to hear it without switching, **Use this voice** to keep it. Then shape it with **Pitch** (−25 % deeper to
+25 % higher; the pace stays) and **Speed** (70–140 %). The Pi remembers the choice (`state/voice.json`).

- English: women's and men's voices with US, UK, Scottish and Northern English accents; *vctk* (109 UK
  speakers with many accents) and *libritts r* (904 US speakers) let you pick a speaker by number.
- German: Thorsten (also *thorsten emotional*: 8 moods by speaker number), Karlsson, Pavoque, Kerstin, Ramona,
  Eva K, and *mls* with 236 speakers. Most German voices other than Thorsten are lower quality.
- Whether a voice is a woman's or a man's is what its author says; some say nothing. Listen with Preview;
  the many-speaker sets hold every kind of voice.

Console: `voice` (the current choice), `voice list en`, `voice try en ryan`, `voice use en vctk 17`,
`voice pitch de -8`, `voice speed en 110`, `voice reset en`.

The body's page shows the audio link under *Status*. If nothing is heard: the *Voice* card says whether the
body's audio link is connected and whether a voice is missing. Listening (the body's microphone) follows in
the next step of Milestone 4.

## Making the Robot Listen

Milestone 4, slice B. The body's microphone sends sound to the Pi only while the Pi asks for it **and
privacy is off**: with the red Privacy key on, nothing is sent, in every mode. **Switch privacy on for phone
calls and private conversations.** No sound is saved while listening; what was heard shows in the panel and on
the body, and goes into the log file only if you switch that on (`listen log on`).

On the Pi (once): `pip install -e '.[listen]'` in `pi-companion/`, `tools/get_whisper_cpp.sh` (builds
whisper.cpp for the Pi 5, ~2 minutes, and fetches the tiny and base speech models, ~125 MB; add `small` for
that one too), `tools/get_stt_models.sh` (the older faster-whisper engine's models, ~600 MB: used where
whisper.cpp or a model is missing) and, for the wake phrase, `tools/get_wake_models.sh`.

**Three ways to start listening** (the panel's *Listening* card, or `listen mode tap|wake|always`):

| Mode | How | Note |
|---|---|---|
| **Tap to talk** (default) | a **tap on top of the head** (its touch sensor: a short touch across all three zones, front to back: a flat hand or fingers laid along the top; a fingertip alone does not count), the green **🎤 Talk** button in the body's status bar, the Talk keycap, *Listen now* in the panel, or `listen` | listens for one sentence; a tap on the head only starts it, a second tap on the body's button or key (after 1.5 s) stops it; a hand resting on the head (over 1.5 s) does not count |
| **Wake phrase** | say the phrase; the robot answers "Yes?" and listens for one sentence | the phrase in use is the trained "Hey Robot" (others below); it must be clear: it once took part of a phone call for it |
| **Always** | just speak | every sentence it hears counts: use only when you are alone |

The robot does not listen while it speaks, and not at all while privacy is on: a Talk tap then does nothing. A sentence ends about 0.8 s after you stop; it is then turned into
text in English or German (decided per sentence) by **whisper.cpp**, in **0.2–0.8 s** with the base model
(the longer the sentence, the longer it takes; until 2026-12-07 it was ~3 s for every sentence, because the
old engine always worked through 30 s of sound). On the *Listening* card: **Model: base** (the default) or
**Model: small** (`listen model base|small`; small takes 0.7–2.5 s and is not clearly better), and
**Engine: auto** (whisper.cpp where it is installed, the default) or **Engine: faster-whisper** (the old
engine, ~3 s; `listen engine auto|whisper.cpp|faster-whisper`). The card shows the one in use ("speech model
base (whisper.cpp)"); the choice is kept across restarts.

**What you see:** the head's side LEDs turn **green** while it listens (otherwise they show the hair's colour,
the helmet's shell colour for the robot helmet, or stay off); the body's status bar shows the mode (`🎤 tap`, `🎤 say "hey robot"`, `🎤 always`) and
`listening...` / `thinking...`; the Talk button turns red while it listens and amber while it thinks; the
body shows "Listening..." and then "I heard: ..." for a few seconds. The panel lists the last sentences.

**Settings on the *Listening* card:** *Wake phrase* shows the phrase in use; pick another from the list and
press **Change wake phrase** (`listen phrase hey mycroft`). Installed: hey jarvis, hey mycroft, alexa,
hey rhasspy; more with `tools/get_wake_models.sh NAME`. **Your own phrase:** type it under *Your own phrase*
(1–5 words, English or German, e.g. "hey robot") and press **Use this phrase** (`listen phrase hey robot`); it
works at once. The Pi then turns every short utterance (up to 5 s) into text with Whisper's tiny model (~0.3 s
with whisper.cpp)
and wakes when the phrase is in it, allowing a small mishearing ("hey Robert"). Say more in the same breath
("Hey robot, what time is it?") and that is taken as the sentence, without "Yes?". It reacts a little later than a
trained phrase and works harder while people talk. Typed phrases stay in the list (marked "typed").

**Train a model for your phrase:** press **Train a model** (`listen train hey robot`; once per Pi first:
`tools/get_wake_train.sh`, ~250 MB). The Pi trains in the background at low priority: the first training
downloads ~4 GB of training data once and takes ~25 minutes (most of it making the phrase in its 24 voices);
the card shows the progress and **Stop training** (started again, it continues where it stopped). When it is
done and the phrase is the typed wake phrase in use, the trained model takes over by itself. It listens all
the time at little cost, and each time it thinks it heard the phrase, Whisper checks the last 3 s (~0.3 s)
before the robot wakes, which filters out its false triggers (measured: ~0.75 an hour on everyday audio before
the check). The card shows how the phrase was last heard ("checked" after Whisper's check). **Head-tap sensitivity** (1–16, default 13; higher
reacts to lighter taps; `listen touch 14`) is saved on the head; raise it if taps are missed, lower it if the
head starts listening by itself.

**It answers** (*Replies* on the *Listening* card, `listen reply off|echo|canned|claude`): **Simple answers** (the
default) answers greetings, "how are you", "what time is it", "what's the date", "thank you", "who are you",
"can you hear me", good morning/evening/night and goodbye, in English or German as you spoke; anything else
it says back ("You said: ..."). **Echo** always says it back; **Off** only shows it. The panel lists each
sentence with its timing and the reply. Nothing leaves the Pi in these three modes. **Claude** lets Claude
answer (see *Talking with Claude* below).

**The face listens too:** while it listens the head looks attentive (curious); while it turns speech into text
it shows its thinking face with a small head tilt; then it goes back to its mood.

**Interrupt it:** tap the head or the Talk key while it speaks: it stops at once and listens.

**Captions:** tick *Captions under the body* on the panel's *Body display* card (`body captions on|off`) and
the body shows what the robot says and what it heard ("You: ...") centred under the figure, up to four lines,
for as long as it takes to say. *Style* (`body captions style comic|plain`): **Comic** (the default) puts what
it says in a white speech bubble with a tail up to the robot, and what it heard in a pale yellow box; **Plain**
is a dark strip (white text, blue for what it heard). They hide under a full-screen card.

**Status bar:** choose what the body's status bar shows with *Status bar* on the panel's *Body display* card
or in the body's menu (Menu → *Status bar*); both show the same choice (`body statusbar LAYOUT`):

| Layout | Shows |
|---|---|
| Full (default) | Wi-Fi, network name, address, Claude cost, Pi, ms, fps |
| Standard | Wi-Fi, Claude cost, Pi, ms, fps |
| Simple | Wi-Fi, Claude cost, Pi |
| Clock | the time, Wi-Fi, Claude cost, Pi |
| Network | Wi-Fi, network name, address, signal (dBm), Pi, ms: for Wi-Fi trouble |
| Minimal | nothing more |

The voice input mode (tap, always, or say "hey robot"; listening..., thinking...) is always shown beside the
Talk button, and Privacy when it is on. The clock uses the Pi's time zone, which the Pi sends to the body when
it connects. Whether the Claude cost shows at all is set on the *Claude* card (*On the body's status bar*).

`listen record [S]` records S seconds into `state/recordings/` and shows the level (to check the microphone).

## Talking with Claude

The robot can answer with Claude (Anthropic's AI). You need an API key from your Anthropic account
(console.anthropic.com → *API keys*; the account needs credit).

1. On the panel's **Claude** card, paste the key into *API key* and press **Save key** (or Enter). The key is
   kept on the Pi only (`state/secrets.json`, readable by the companion's user only) and never shown again: the
   card shows only "set, ends in …4f2a". **Remove key** deletes it. A key in the Pi's environment
   (`ANTHROPIC_API_KEY`) is used instead, if set.
2. Press **Test**: one tiny request, then "works: Opus 5.5 answered in 1.2 s", or why not (the key was not
   accepted, no credit left, no connection).
3. Choose **Claude** under *Replies* on the *Listening* card (`listen reply claude`).

Now talk to it as usual (Talk key, head tap or the wake phrase). The face thinks until Claude has written its
first sentence; the robot speaks it at once and the next ones as they are written, in the language you used,
each with its caption. With Opus the first words come about 2.5–3 s after the robot has understood you, with
Haiku about 1.5 s (plus the 0.2–0.8 s speech-to-text takes). A tap on the head or the Talk key stops it at once;
what it had said so far stays in the conversation. This works in every listening mode, *always* included;
saying "stop" while it talks does not work yet (it does not listen while it speaks, or it would hear itself:
that needs echo cancellation, a later step).

**Asking on:** after Claude has answered aloud, the robot listens on for 6 seconds (green LEDs, the curious
face): just ask the next question, no wake phrase or tap needed. Silence sends it back to waiting; a voice
command ("stop", "louder") is done and ends it too. *Listen on after an answer* on the *Listening* card sets
it (off, 4, 6 or 10 s; `listen followup off|2..20`). Not in the *always* mode, which listens anyway.

**Small talk:** off by default: it answers what you ask and only asks back when it really cannot answer without
knowing something. Switched on (*Small talk* on the *Claude* card, the body's menu, or `claude smalltalk on`)
it chats like a friend and asks questions back now and then. A change starts a new conversation. It remembers the conversation while you talk and
forgets it after 10 quiet minutes (**New conversation** starts over at once). Voice commands (stop, privacy
on, louder...) still work and never go to Claude.

**While it speaks** the head moves a little at the ends of sentences (a slight dip or turn, not at every
sentence), blinks there rather than in the middle, and its eyes look at you (by radar), even with *Follow people*
off.

**Feelings on the face** (on by default; *Feelings on the face* on the *Claude* card, or `claude emotions
on|off`): Claude marks how it feels before a sentence (happy, sad, surprised, curious, thinking, sleepy,
excited, angry, neutral, also mild or strong), and when it agrees or says no. As that sentence starts to play,
the face and the body show the feeling and the head **nods** or **shakes**, or **leans in** when you
tell it something personal (an answer that starts with "yes",
"that's right", "genau" … always nods, one that starts with "no" or "nein" shakes); a moment after the answer the face
is calm again. You never hear or read the marks (not in the captions, the workspace or the archive). A change
starts a new conversation. *Nod* and *Shake* are also buttons on the *Head* card (`gesture nod`, `gesture
shake`).

*Model* chooses Claude's stronger model: **Opus 5.5** (the default, the smartest) or **Sonnet 5.5**; **Haiku 5.5**
is the fast and cheap one (about 1/40 of Opus). *Which model answers*:

- **Haiku** (the default): Haiku answers everything. Say **"think harder"** (also "think carefully", "denk
  genauer nach", "denk gründlich nach") in your question and that question goes to the stronger model, with more
  thinking; said on its own ("Think harder!"), it asks your previous question again that way.
- **Auto**: Haiku answers, and hands a question to the stronger model by itself when it cannot answer it well
  (careful reasoning, expert knowledge, calculations, planning); the robot says "Let me think about that
  properly" meanwhile. "Think harder" works here too.
- **Always the model above**: every answer from the chosen model.

A used-up budget answers with Haiku in every mode. The card shows how long the last answer took and the tokens
used. The first answer of a conversation costs a little more (Claude's instructions are stored in Anthropic's
cache first: about 3–4 cents with Opus, a tenth of a cent with Haiku); later answers in it cost less.

**Privacy:** only in the *Claude* mode does what the robot hears leave the Pi: the text of each sentence (not
the sound) goes to Anthropic. The red Privacy key stops all listening as before.

Console: `claude` (status), `claude key KEY|remove`, `claude test`, `claude model ID`, `claude forget`,
`claude mode haiku|auto|fixed`, `claude ask [en|de] TEXT` (the answer as text, nothing spoken), `listen hear [en|de] TEXT` (typed text answered
exactly as if the robot had heard it: spoken, with the cards; for trying things out without talking).

### The body camera: "What is this?" and "Scan"

The body has a camera (a 2 MP camera on the body board, facing forward). It takes a picture only when you ask:

- **What is this?** Hold something up and say "What is this?" (or "Look at this", "What am I holding?", "Was ist
  das?"), or press **📷 What is this?** in the panel's menu or the body's menu (≡ Menu). Claude says what it sees.
  (*What do you see?* uses the head camera: see below.)
- **Scan:** hold up a page and say "Scan this" (or "Read this", "Scanne das", "Lies mir das vor"), or press
  **📷 Scan**. Claude writes out the whole text on the **Workspace** page; the robot says "Let me see" and
  then reads only a short summary.
- On the **Workspace** page, **📷 Take a picture** adds a picture from the body camera to the message you are
  writing; ask anything about it.

**Aiming:** before each of these photos the body shows what the camera sees, live, in the card beside the figure,
with a countdown 3, 2, 1, so you can hold the thing where the camera sees it. A tap on that picture takes the photo
at once. The photo then stays on the body for a few seconds.

**Settings** (the panel's **Camera** card): *Photo resolution* 1280 × 720 (the default) or 1920 × 1080 (sharper text
for *Scan*, but about twice the cost per photo at Claude); *Countdown before a photo* off or 1–5 seconds (default 3;
"off" takes the photo at once, without the live picture). Console: `camera size 1920x1080`, `camera countdown 2`.
With 1920 × 1080 the live picture moves more data; the live view in the browser may be a little slower.

**Live view in the browser:** the **Camera** card on the panel's *Robot* page shows the body camera live (*▶ Live
view*, about 8 pictures a second; it stops when you press it again, close the page, after 5 minutes, or with
privacy on). *📷 Take photo* shows a photo there; *What is this?* and *Scan* work as above. The picture comes
through the Pi, behind the panel's password, and any number of browsers can watch at once.

**The camera is locked to the Pi** (since 2026-12-05): the body's camera answers only requests that carry its key,
which the Pi makes once, keeps (`state/secrets.json`) and gives the body each time it connects. Nobody else on the
network can take a picture or watch, and no browser ever sees the key. Right after the body starts, before it has
reached the Pi, the camera is locked; the robot then says so ("My camera is locked…") and it works a moment later.
Since M1.4 the body's settings page needs the login too, and the key goes only to the paired Pi over TLS.

The pictures go to Claude (Anthropic) only at these moments, and are kept with the answer in the archive on the Pi.
With privacy on (the red key) the camera takes no pictures, and a camera symbol shows on the body's status bar
whenever it takes one. The lens has a fixed focus: hold things at least 30–40 cm away. Console: `camera what|scan
[en|de]`, `camera snap` (a picture into `state/recordings/`).

### The head camera: "What do you see?"

The head has a small camera of its own, in the face above the screen (the CoreS3's 0.3 MP camera, 640 × 480). It
moves with the head, so it sees what the robot is looking at, usually you. Since 2026-12-06:

- **What do you see?** Say "What do you see?" (or "What can you see?", "Look at me", "What are you looking at?",
  "Was siehst du?", "Sieh mich an", "Schau mich an"). The head takes a picture at once (no countdown) and Claude
  says what is in front of the robot. If the head is away or has no camera, the body camera answers instead.
- *What is this?* and *Scan* stay with the body camera: it is sharper and fixed, better for things you hold up and
  for text.
- The panel's **Camera** card has a *Camera* choice, **Body** or **Head**: *Live view*, *Take photo* and *What do
  you see?* then use the head camera (its live view: about 2 pictures a second; resolution and countdown are the
  body's only). Console: `camera head see [en|de]`, `camera head snap`.
- A small **camera symbol** shows at the right of the head's face while its camera is on (it switches off 30 s
  after the last picture).

**Eye contact** (since 2026-12-06): while the head follows people and the radar sees someone, the Pi looks for
faces in the head camera (about 2 pictures a second) and the head then looks at your face, not just where the
radar guesses it (the radar is off by a few degrees and aims at a guessed face height). Sideways the correction is
small (at most 10°); up and down the camera decides, up to the head's full tilt, because the radar cannot tell how
high your face is. It is only for the person the radar already follows; with no face it fades back to the radar alone.
The camera symbol shows on the head's face while it looks; nothing is kept or sent anywhere. Switch it on or off
with *Eye contact* on the panel's **Camera** card (its status line shows whether it looks, how fast, and how much
it steers; with *Head* and *Live view* on, the faces it finds are framed in green) or `vision faces on|off`;
`vision` shows the status. It needs the face detector on the Pi once: `tools/get_vision.sh` (OpenCV and a small
model, ~230 KB), then restart the companion. After the Pi swap the Hailo-8L can take this over.

**Privacy covers the head too.** The body's red key still switches privacy; the Pi passes it on to the head, which
then shows a **crossed-out eye** at the right of its face and keeps its camera off. The head camera also stays off
until the head has heard the privacy state from the Pi after it starts, and whenever it is not connected to the Pi.
Like the body's, the head's camera answers only the Pi (its key), and pictures go to Claude only when you ask.

### The workspace: write to the robot, with text, pictures and documents

The **Workspace** page shows the robot's current conversation with Claude as it happens: what you said by
voice ("said"), what was written here ("written"), and each answer as Claude writes it, with the model, the
cost, the sources and a **Copy** button. Write in the box and press **Send** (Enter; Shift+Enter for a new
line). Paste a long text, or paste, drop or add (**📎 Add**):

- up to four **pictures**: made smaller in the browser first (at most 1568 px, JPEG), and the robot can talk
  about them ("what is this plant?"). A picture on its own asks "What do you see?";
- up to three **documents**, 8 MB each and 15 MB together: **PDF** (Claude reads the text and also sees each
  page, so tables and charts count; at most 100 pages), **Word** (.docx: the Pi takes out the text; pictures
  in it are left out) and **text** files (.txt, .md, .csv). A document on its own asks for a short summary.

A document stays in the conversation, so it is sent again with each later question until the conversation is
forgotten (at the cheaper cached price, but a long PDF still makes each answer cost more; **New conversation**
when you are done with it).

- **The robot says the answer** (on by default): the answer is spoken as usual (short) and shown here. Off: it
  is only written here, and Claude may then answer at length, with headings and lists.
- **Language:** *as written* guesses English or German from the text (for the voice); or choose one.
- **Stop** ends the answer and the voice; **New conversation** starts afresh.

It is the same conversation as by voice: ask by voice afterwards ("and what about the second point?") and the
robot knows what was written, and the other way round. Written messages go to Anthropic whatever the reply
mode is, and only one answer is written at a time. The conversation is forgotten after ten quiet minutes; the
answers stay in the archive (marked "workspace", with "[1 picture, report.pdf]" after the question), together
with the pictures and documents that came with them. Use it at home or in the hospital, on the same network as the Pi: from outside it needs the logins of
M1.4 first.

### The archive: every answer, to search and copy

Every question Claude answers (by voice, on the workspace page, typed with `listen hear`, or `claude ask`) is
kept with its answer on the Pi, in `state/archive.db` (readable only by the companion's user). The
**Archive** card (on the Workspace page) lists them
newest first with the time, the language, the model, the cost, the tools used and the sources, and the pictures
(small; a click opens them) and documents (a click opens or downloads them) of workspace questions; type words into
the search box (every word must match, in the question or the answer, also as the start of a longer word) and
press **Search**; **Older answers** pages back. Each entry has **Copy** (question and answer), **Copy answer**
and **Delete** (tap twice). *Keep Claude's answers* switches it off; *for N days* (default 90) sets how long
they stay (older ones are deleted at once and then daily); **Delete all** empties it. An answer stopped by a tap
is kept with what was said, marked "interrupted". Nothing in the archive leaves the Pi, and the words you search
for never go into the log.

Console: `archive`, `archive on|off`, `archive keep DAYS`, `archive search [TEXT]`, `archive delete ID`,
`archive clear`.

### Weather and web search

**The robot answers the everyday weather questions itself, without Claude** (since 2026-12-08: free and
immediate): "What's the weather (like)?", "Will it rain (today)?", "How cold is it?", "What's the weather
tomorrow?", "How's the air?", "Pollen?" and the German ones ("Wie ist das Wetter?", "Wie wird das Wetter
morgen?", "Regnet es heute?", "Wie ist die Luft?", "Pollenflug") get a short spoken summary for where the robot
is (now, today's range and rain; tomorrow; or the air quality and pollen) and the weather card. Anything else
about the weather ("Will it rain in Hamburg tomorrow?", "Should I take an umbrella?") goes to Claude, which
looks it up. The weather comes from Open-Meteo
(free; only the place's name and coordinates go there). Web search runs at Anthropic: up to 3 searches per
answer, about 1 cent each on top of the tokens; switch it off with *Claude may search the web* on the
*Claude* card (`claude search on|off`; it starts a new conversation). The card shows which tools the last
answer used and the sources it cited. Answers that look something up take longer (about 7–8 s for now).
Console: `weather [PLACE]` shows what Claude would get.

**The weather card:** after an answer that looked up the weather, the body shows a weather card while the robot
speaks, and it stays until you **tap it** (the full-screen card: tap anywhere) or say **"thanks"** ("thank you",
"close", "danke", "vielen Dank", "schließen"; the robot answers "You're welcome"). It shows the place, now (icon, temperature, sky, feels like, wind), the next hours and the next
days, in the language you asked in. It sits beside the figure (landscape) or below it (portrait). The **Weather
card** button on the *Body display* card shows it any time; console: `weather card [en|de] [PLACE]`, or
`weather full …` for full screen. The robot keeps a forecast for **60 minutes** (*Keep the weather for* on the
*Claude* card, `weather keep MIN`, 5–360) and only looks it up again after that. Open-Meteo is free either way;
a question Claude answers costs about 1 cent, one the robot answers itself nothing. The card also shows the
**air quality** (the European index: good, fair, moderate, poor…) and **high pollen** (alder, birch, grass,
mugwort, ragweed; Europe, in season; from Open-Meteo's air-quality service). The Pi draws it (`tools/get_fonts.sh` once, for umlauts) and the body
fetches it from the Pi.

### Official weather warnings

*Since 2026-12-08.* The robot checks the German weather service's (**DWD**) official warnings for where it is
every 10 minutes (through Bright Sky, free; only the place's coordinates are sent; outside Germany there is no
warning service and it stays quiet). From the level you choose (default **moderate**: gales, heavy rain,
thunderstorms, black ice; *minor* adds frost and light warnings; *severe* and *extreme* only the serious
ones), a **new** warning:
- shows at once as a **red card** on the body (the event, the area, from when to when, what to expect and
  what to do; a tap or "thanks" closes it);
- shows on the body's **status bar** in red (instead of the cost) until it expires;
- is **said once**, the first time someone is near the robot (the radar) and it is not talking or listening:
  "Official weather warning for Lankwitz: storm gusts, from 16:00 until 18:00. There is more on my screen."
  Not during the **quiet hours** (default 22:00–07:00): it waits until they are over;
- is part of every weather answer, the robot's own and Claude's.

Settings on the *Claude* card under *Keep the weather for*: **Official weather warnings** on/off, the level, a
**Test** button (a made-up severe warning for 30 minutes: card, status bar and announcement), the warnings now,
and the **quiet hours** (nothing is said unasked between them; the card and the status bar still show).
Console: `weather warnings` (the state and the active ones), `weather warnings on|off`, `weather warnings
level minor|moderate|severe|extreme`, `weather warnings every MIN` (5–60), `weather warnings check`,
`weather warnings test [LEVEL]`; `quiet [HH:MM HH:MM]` (the same time twice: no quiet hours).

### Timers, alarms and reminders (medication too)

*Since 2026-12-08.* Set them by voice, on the panel's **Reminders** card (Home page) or by asking Claude in
your own words. The usual phrasings are understood by the robot itself, in English and German (no Claude, no
cost); anything else goes to Claude, which can set, list and cancel them too.

| Say | It does |
|---|---|
| set a timer for 10 minutes · timer 5 minutes for the eggs · a timer for half an hour · stell einen Timer auf zehn Minuten · Timer für eine Viertelstunde | a timer; the status bar counts it down ("Timer 9:41") |
| how long is left · timer · wie lange noch | the time left |
| wake me at 7 · wake me tomorrow at 6:30 · wake me on weekdays at 7 · weck mich um 7 · weck mich werktags um halb sieben | an alarm (a plain "7" is 7 in the morning) |
| remind me at 8 pm to take my tablets · remind me every day at 8 pm to take my tablets · remind me to call Anna in 20 minutes · remind me tomorrow to call the doctor · erinnere mich um 20 Uhr an meine Tabletten · erinnere mich jeden Tag um acht Uhr abends, meine Tabletten zu nehmen | a reminder, once, every day, on weekdays or every Monday (…); without a time of day "tomorrow" means 9:00. A plain "at 8" is the next 8 o'clock (20:00 if the morning has passed); the robot says the time it understood, so you can correct it |
| what are my reminders · meine Erinnerungen | says them and shows them on the body |
| cancel the timer · cancel the alarm · cancel the reminder about Anna · cancel all reminders · lösche den Wecker · lösche die Erinnerung an Anna | cancels it |

**When one is due** the robot chimes, says it ("Reminder: take your tablets. Say done when you have.") and shows
a card (purple for medication: tablets, pills, drops, insulin…). Then it waits for an answer:
- **"done"**, "thanks", "stop", "I took them" (**"erledigt"**, "danke", "hab ich", "ich bin wach") or a **tap**
  on the card: answered. A one-off goes; a repeating one waits for its next time;
- **"snooze"**, "later", "not now" (**"später"**, "nicht jetzt"): again in 10 minutes;
- no answer: it rings again after 5 minutes, 3 times in all; then it gives up and the panel lists it under
  *Not answered*.

They ring in the quiet hours too (you asked for them), and wait at most 30 s for a conversation to finish.
They are kept on the Pi (`state/schedule.json`) and survive a restart; one that was due while the robot was off
rings late if it is less than 2 hours late.

**Panel (Home, Reminders):** the list with a *Delete* button each; add a reminder, an alarm or a timer (*When*:
`20:00`, `+20` for in 20 minutes, `2026-12-24 09:00`, or as you would say it, "tomorrow at 8"; *once*, *every
day*, *on weekdays*, *every week on* a day); timer buttons for 1, 5 and 10 minutes; *Show on the robot*; *Done*.
Console: `timer [MIN [LABEL] | cancel]`, `remind` (the list), `remind add reminder|alarm|timer WHEN [| TEXT]`
(WHEN also `daily 20:00`, `weekdays 07:00`, `weekly mon 09:00`), `remind cancel ID|all`, `remind done`,
`remind snooze`, `remind card [en|de]`, `remind say TEXT` (a voice command as if heard).

### What it costs, and budgets

The robot counts what it spends at Anthropic's list prices: every answer, web search and note clean-up. The
*Costs* section of the *Claude* card shows today, this month and, once you enter it, about how much credit is
left. Anthropic does not tell the robot the account's credit, so:

1. Look up the credit on console.anthropic.com (*Billing*), type it into *Credit on the account* and press
   **Set credit**. Do it again after each top-up; "left" counts from then.
2. Optionally set a **budget per day** and **per month** and press **Save budgets**. At 80 % it says so once a
   day after an answer. At the limit it answers with Haiku (about 40× cheaper), or, if you choose *simple
   answers only*, it says the budget is used up.
3. *Warn below* gives a warning once a day when the credit left drops under that amount.

Rough costs: a short answer with Opus is well under a cent; a weather answer about 1 cent; one with a web
search 2–3 cents. Each answer's cost is shown on the card and in the *Listening* history. Spending elsewhere on
the same account (the Console, other projects) is not seen. *On the body's status bar* (always, only when low,
never) puts "Claude $18.40" (or "$0.42 today" with no credit entered) on the body's status bar, left of
the Pi status: amber when credit is low or a budget is near, red when it is used up.

Console: `cost`, `cost credit USD|off`, `cost budget day|month USD|off`, `cost limit haiku|simple`,
`cost warn USD`, `cost body always|low|off`.

### Your profile: who you are, where the robot is, notes

Claude knows only what the robot tells it. The panel's **Profile** card holds what it should always know:

- **Name**, **Languages** and **Things to know** (a few sentences about you); press **Save**.
- **Places**: add each place with a name and a city (e.g. *Home*, *Hospital*). On a place, **Here now** ties it
  to the network the Pi is on at the moment; when the Pi is back on that network, the robot knows it is
  there. Do this once at each place. A place without a network is used when no network matches. The card
  shows the place it is at now.
- **Notes**: things to remember. Add, edit or remove them on the card, or by voice: *"Remember that my
  sister is called Anna"*, *"Forget that I like tea"* (*"Merk dir, dass …"*, *"Vergiss …"*). In the *Claude*
  reply mode, Claude (Haiku) first fixes words the speech recognition misheard ("I like ASAN T" becomes
  "Likes Assam tea") and the robot says the note back ("Okay, I'll remember that you like Assam tea"), so you
  hear whether it understood; otherwise the note is kept as heard. *Forget* removes the note that best
  matches what you said. On the card, **Edit** opens the note in place (Enter saves, Escape cancels) and
  **Remove** asks "Sure?" first (tap again).

The profile goes to Claude at the start of each conversation; a note made by voice counts at once, changes on
the card from the next conversation (or press **New conversation** on the *Claude* card). It is kept on the Pi
only (`state/profile.json`) and, in the *Claude* reply mode, sent to Anthropic with each conversation. The log
shows only `profile note add ****`, never the text.

Console: `profile` (status), `profile name|languages|about [TEXT]` (no text clears it),
`profile place add NAME | CITY`, `profile place set ID NAME | CITY`, `profile place here ID`,
`profile place remove ID`, `profile note add TEXT`, `profile note edit ID TEXT`, `profile note remove ID`.

## Voice Commands

Short phrases that make the robot do something, in English or German, whenever it listens (a Talk tap, the
wake phrase, or always). The whole sentence must be the command ("Hey Robot, stop" counts; "don't stop the
music" does not), so ordinary talk never triggers one. Nothing leaves the Pi.

| Say | It does |
|---|---|
| stop · be quiet · stopp · sei still | stops talking |
| privacy on · stop listening · Privatsphäre an | switches privacy on (only the red key switches it off) |
| follow me · track me · start tracking · tracking on · look at me · folge mir · verfolge mich · schau mich an | follows you with the head |
| stop following · stop tracking (me) · don't track me · tracking off · nicht folgen · hör auf, mich zu verfolgen · nicht verfolgen | stops following (it says so if the head is not connected) |
| louder · quieter · lauter · leiser | the speaker's volume up or down by 15 % |
| calibrate the radar [at 70 centimeters] · Radar kalibrieren | starts the radar calibration (1 m if no distance) |
| where am I · how far am I · can you see me · wo bin ich · siehst du mich | says how far away and to which side the radar sees you (and anyone else), for checking the calibration |
| remember that … · merk dir, dass … | keeps a note in your profile (see *Your profile*) |
| forget that … · vergiss … | removes the note that best matches |
| what time is it · what's the date · wie spät ist es · welcher Tag ist heute | says the time and the date, and shows the clock card: the time in large bold digits, the date and this month's calendar with today marked (updated each minute; closed with a tap or "thanks"). Never goes to Claude, so it costs nothing |
| what's the weather · will it rain · how cold is it · wie ist das Wetter · regnet es heute | says the weather now and today where the robot is (and any official warning) and shows the weather card; no Claude, no cost |
| what's the weather tomorrow · will it rain tomorrow · wie wird das Wetter morgen | tomorrow's weather, the same way |
| how's the air · air quality · pollen · wie ist die Luft · Pollenflug | the air quality and the pollen now |
| set a timer for 10 minutes · wake me at 7 · remind me at 8 pm to take my tablets · what are my reminders · Timer auf 10 Minuten · weck mich um 7 · erinnere mich um 20 Uhr an meine Tabletten | timers, alarms and reminders (see *Timers, alarms and reminders*) |
| done · snooze · erledigt · später | answers what rings now, or puts it off 10 minutes |
| thanks · close · danke · schließen | answers what rings; closes the weather, warning, clock or reminder card (only while one is shown; otherwise it is ordinary talk) |
| what can you do · help · was kannst du | lists the commands |

During the radar calibration it also listens by itself after each question: **start** (or ready, go, los),
**save**, **again** (nochmal) and **cancel** (abbrechen); it says the result aloud. A tap on the screen
still works.

## Calibrating the Radar

The head turns the radar's targets into the robot's own directions (+x = its right, straight ahead = in front
of the face). For that it needs to know where the radar sits and which way it points. Where it sits is measured
with a ruler and typed in once; which way it points is found by walking a line in front of the robot.

**Why walking:** the LD2450 follows a moving person well, but loses and wanders off a person standing still,
and its distances are only good to about 15 cm. A walk gives it dozens of positions along a straight line, and
the direction of that line is what the calibration needs.

**Once, with a ruler:** how far the radar sits from the head's turning axis, to the robot's right (+) or left
(−) and in front (+) or behind (−), and how far below the eyes. Enter them in the panel's *Radar* card or with
`radar cal set x 4`, `radar cal set y -3`, `radar cal set height 12` (cm). They stay on the head.

**The two walks** are fitted as one line; they may differ by up to 15° (more and it asks you to walk
again; over 5° the result says so).

**You need:** the radar mounted **upright** (the board on its short edge, antennas facing you; lying flat it
measures almost no sideways position), a straight line on the floor (tape) parallel to the robot's face, 1 m in front of it (1.5 m if
the room allows), about 1 m long to each side of the centre, and only you in front of the robot.

**Start it** in one of three ways:
- On the body's touchscreen: tap **≡ Menu** at the bottom right, then **Calibrate radar at 70 cm** (where
  you sit) or **at 1 m**.
- In the control panel: the *Radar* card, **Start calibration** (the line's distance, and the ruler values).
- In the console: `radar cal start 100` (the line's distance in cm), then `radar cal go`.

**Where you sit:** calibrate on a line at about the distance you usually are from the robot (the body's
menu offers 70 cm and 1 m; the console and the panel take any distance from 50 cm). The line reaches as
far to each side as it is away from the robot (70 cm at 70 cm, at most 1 m). By voice: say *"calibrate the
radar at 70 centimetres"*, then *"start"*, *"save"*, *"again"* or *"cancel"* when it asks.

**Then follow the prompts.** They appear on the body's screen beside a live radar plot, in the panel, and are
spoken, so you don't need to go back to the screen:
1. The plot shows what the radar sees right now (each dot a target). Check that only you show up, then tap
   **Start**.
2. Go to the end of the line on **your left** (the robot's right) and stand still, facing the robot. When the
   robot has found you (a white ring on the plot), it says *walk*. Standing still in the middle doesn't
   count: left and right come from the direction of your first walk, so it waits until you are at the end.
3. Walk slowly along the line to the other end, and stand still there. Your path appears in violet.
4. When it says so, walk slowly back to where you started and stand still.
5. Check the result (left/right, how far the radar is turned, where along the line it saw you) and tap
   **Save**, or **Again**.

The two walks must agree. If something goes wrong (nobody found, the radar lost you, the walk was too short
or not straight, the walks disagree) the prompt says what to do and offers **Again**. **Cancel** changes
nothing. If the result says the line came out at a different distance than the one you set, check the
ruler values.

**Check it:** stand in front of the face: the panel's radar plot shows you on the centre line at your
distance; step to the robot's right: your dot moves right. Or ask **"Where am I?"** (*"Wo bin ich?"*, also
*"how far am I?"*, *"can you see me?"*): the robot says how far from its head and to which side it sees each
person, nearest first, and what the radar itself measures (console: `radar where [en|de]`). Stand with your
chest on a measured spot (for example 1 m in front of the face) and compare:
- the distance it says is right: done;
- it is off by the same amount everywhere, and the radar's own distance is right: the ruler values are off;
- the radar's own distance is already off: that is the sensor (its distances are good to about 15 cm), not
  the ruler values.

With nobody in front of the robot it should say *"I don't see anyone"*; anything it does see then is a
reflection (see below). The grey rings are what the sensor sees raw. If the
radar never shows you on one side (as happened on the robot's left in November 2026), look for something
next to the radar that blocks or reflects on that side.

**By hand:** `radar cal` shows the values in use; `radar cal set sign -1`, `radar cal set aim 10` (degrees),
`radar cal set x -15`, `radar cal set y 4`, `radar cal set height 12` (cm, the radar seen from the head);
`radar cal reset` goes back to the defaults. Re-run the routine whenever the radar or the head is moved.

## Device Portal

Once Wi-Fi is connected, open (the robot login; see [Logins, HTTPS and pairing](#logins-https-and-pairing)):

```text
https://<stackchan-ip>/
```

The portal reports:

- device identity
- firmware version
- Wi-Fi state
- IP address
- RSSI
- Pi WebSocket state

It is the head's device console: it also has **Follow people**, a radar plot, the radar calibration in
use and head buttons (see the table in *Web pages and network ports*). Wi-Fi credentials remain in
`secrets.h`.

## Body Display Setup

The body display is the ESP32-P4X-Function-EV-Board v1.6 with its 7" screen. Power the board and the
LCD adapter from separate USB supplies. The StackChan is usually plugged in too, so always name the
port when flashing:

```bash
cd p4-body-firmware
python3 tools/list_p4_ports.py                                  # which port is the P4
pio run -e esp32-p4x-evboard -t upload --upload-port <port>
pio device monitor -e esp32-p4x-evboard --port <port>
```

**Updating the body over Wi-Fi (no USB cable).** Once the body runs a firmware with OTA (from 2026-10-03)
and `include/secrets.h` has an `OTA_PASSWORD` (copy `secrets.example.h`; the head's password works too):

```bash
tools/body_ota.sh <body-address>      # builds, uploads, waits until the body is back
```

Or on the body's page: *Firmware update*, choose `.pio/build/esp32-p4x-evboard/firmware.bin`, enter the
password, *Install firmware*. The new firmware goes into the second app slot and has to reach Wi-Fi within
90 s, or the body goes back to the previous one by itself. A wrong password is refused (and the next try
waits a few seconds); a firmware for another board is refused before anything changes. USB is still needed
for the bootloader (changing `CONFIG_BOOTLOADER_*`) and if both slots ever fail.

While the firmware arrives, the body's screen shows **Updating firmware** with a progress bar, then
**Update installed** before it restarts (or **Update failed** for a few seconds, and the body carries on with
its current firmware). The voice link and the radar forwarding to the head pause during the upload.
A body still running a firmware from before 2026-11-30 may crash during an upload over Wi-Fi (nothing is lost:
it restarts on its current firmware); flash it over USB once.

**The body's log** is on its page under *Log* (the last 16 KB, refreshed every 3 s; also `/api/log`), so the
serial cable is not needed to see what it does.

The upload first checks the chip revision and refuses to flash an image built for the other board.
If the board keeps rebooting into "waiting for download", press its RST button.

**Wi-Fi (first boot).** The body has no Wi-Fi settings in its build. With no saved network it opens
its own access point, `StackChan-Body-XXXX`, and shows the network name and password on screen. Join it
from a phone or laptop; the setup page opens by itself (otherwise go to `http://192.168.4.1/`).
The password only uses 0–9 and A–F: a round character is always the digit zero, never the letter O. Pick
your network and save: the body restarts and joins it. It remembers up to 8 networks (in your preferred
order, see *Several places, one robot*) and falls back to the access point when none is in range.

**Device console.** On your network, open `http://stackchan-body-xxxx.local/` (the name is in the boot
log and the status bar). It shows the status and lets you set:

- the **Pi address** (IP or host name) and port, applied at once;
- the **rotation** (0/90 = landscape/portrait, 180/270 upside down; applied after a restart), to match how the body is mounted in its 3D-printed shell;
- the **brightness** and whether the status bar is shown.

**Screen.** The body sits top left, under the head; short info cards appear to its right. A long
text takes the whole screen and the body comes back when the card is cleared or expires. The status
bar along the bottom shows Wi-Fi, the Pi link and its round trip, privacy and the frame rate.

**The body's menu.** Tap **≡ Menu** at the bottom right, or long-press anywhere on the status bar. It
takes the whole screen and closes with **Close**, or by itself after a minute untouched:

- **Status** (left), like the head's status screen: board, firmware and its slot, uptime and why it last
  started, frame rate and free memory; Wi-Fi with its signal, the Pi link and its round trip, the head
  (once it asks for the radar); the radar (rate, good and bad frames, frames sent to the head); the voice
  link.
- **Radar plot**: the people the radar sees right now, from above, in the sensor's own view (rings every
  metre, up to 6 m).
- **Controls**: speaker **Volume** and **Brightness** sliders, **Speaker mute** and **Privacy (mic off)**
  switches, **Small talk**, **Follow people**, **Head still** (beside the camera buttons; red while on) (since 2026-12-07, beside *Status*: the head turns to the nearest
  person; green when on, grey while no head is connected), and **Calibrate radar at 70 cm / 1 m** (needs the Pi). The volume is shared with the Pi: the
  last change wins, from the menu or from the Pi, and the control panel shows the body's current volume
  and mute. Mute is the body's own switch: speech still arrives and is dropped. Changes are saved on the
  body.

**Keycaps.**

| Key | Click | Hold |
|---|---|---|
| Key 1 (Talk) | "talk" event to the Pi | 2 s: restart the body |
| Key 2 (Privacy) | privacy on/off (Key 2 LED red while on); kept across restarts | reported to the Pi |

LED colours: connected to the Pi = the Talk key blue and the Privacy key green (red while privacy is on),
amber = joining Wi-Fi or looking for the Pi, purple = setup access point, dim white = no network.

Try it from the Pi console: `emotion happy`, `body show Hello!`, `body clear`, `body status`.

## Bring-Up Order

Do these in order:

1. Flash the firmware over USB.
2. Confirm the display is stable and the boot log has no assertion or reset loop.
3. Confirm Wi-Fi and open the device portal.
4. Start the Pi backend and confirm `Pi link: Connected`.
5. With power off, wire the LD2450 using the mapping in `HARDWARE.md`: to the body display's J1 header if you
   have one (recommended: no cable through the head's joints), otherwise to the head's PORT.C. The head finds
   the radar either way. Mount it **upright**, antenna side facing the user (see HARDWARE.md).
6. Power the radar and check for `RADAR OK` and rising valid-frame counts.
7. Test servo direction with `head` commands while keeping fingers clear.
8. Test `look`, `auto`, `selftest`, and link recovery.

For the body display, follow its own checklist in `HARDWARE.md` (Body display bring-up checklist).

## Watchouts and Lessons Learned

### Use the correct Pi address

The firmware can point to an old Pi address after a network change. A connected
Wi-Fi status does not guarantee a connected Pi link; check `PI_HOST` in the
local, gitignored `secrets.h`, and the Pi address in the body's console.

Pointing both at the Pi's mDNS name (`<pi-hostname>.local`, e.g. set with
`sudo hostnamectl set-hostname <name>` plus the `127.0.1.1` line in `/etc/hosts`)
avoids this: the head and the body resolve `.local` names themselves, so they
follow the Pi when its address changes, as long as they are on the same network.

### The Pi has two networks

The Pi may have addresses on more than one network. Let DHCP supply the default
route on whichever network it is on; a fixed gateway from another network (for
example the home router, taken along to another place) leaves the Pi without
internet. See *No internet on the Pi?* in the first-time setup. Change the route
only with a way back (a local keyboard, or a timed rollback).

### Certificate errors usually mean the Pi clock is wrong

The error:

```text
certificate verify failed: certificate is not yet valid
```

was caused by the Pi clock being in January while the current date was in
September. Fix the clock. Do not disable TLS verification or use insecure
`pip` options.

### SSH prompts may be hidden

If a tool-created SSH terminal is not visible, cancel it and run the command in
a visible VS Code `zsh` terminal. Passwords should be typed directly into the
terminal and never committed or pasted into project files.

### Do not erase flash casually

Never run:

```bash
pio run -t erase
```

and do not use a full erase option in M5Burner. Full erase removes NVS data,
including the factory servo zero values. Normal upload and OTA operations are
safe.

### The web server must start after Wi-Fi

Starting the Arduino HTTP server before the Wi-Fi task initialized caused a
FreeRTOS `xQueueSemaphoreTake` assertion and a visible reboot loop. The current
portal starts lazily after Wi-Fi reports connected. Do not move server startup
back into the earliest boot path.

### The radar cable is not colour-compatible

The supplied LD2450 cable is not Grove-colour-coded:

- black = radar 5 V
- red = radar RX
- white = radar TX
- yellow = radar GND

Connect by labelled function, not matching colours. The complete crossover and
power mapping is in `HARDWARE.md`. On our unit the radar is on the body display's J1 header instead.

### PlatformIO versions

Both firmwares use PlatformIO Core **6.2.0** and the same pioarduino platform, **55.03.313** (Arduino 3.3.13
for the head, ESP-IDF 5.5.6 for the body), since 2026-12-06. Keep the Core and the platform moving
together: a platform release names the Core it needs (`engines` in its `platform.json`) and brings its
own SCons. An older pair (Core 6.2.0 with platform 55.03.39) swapped SCons during every ESP-IDF build and
failed with `No module named 'SCons.Tool.FortranCommon'`.

To update: check the latest stable Core (`pip index versions platformio`) and the latest stable
pioarduino release (github.com/pioarduino/platform-espressif32/releases), change `platform =` in both
`platformio.ini`, upgrade the Core with `~/.platformio/penv/bin/python -m pip install --upgrade
"platformio==<version>"`, then build every environment and run the native tests. If a new toolchain
installs with `Directory not empty` and the link then fails with `cannot find -lm`, the new toolchain
was half-written over the old one: move `~/.platformio/packages/toolchain-xtensa-esp-elf` (or
`toolchain-riscv32-esp`) and the same folder under `~/.platformio/tools/` out of the way and build again.
**Then take a picture with the body camera** (*Take photo* on the Camera card): an ESP-IDF update can
break the camera without any build error. ESP-IDF 5.5.6 changed the camera interface's colour conversion,
and esp_video 2.3.0 then failed every picture ("The picture didn't work"; the body's log shows
`failed to configure format conversion`); esp_video 2.6.0 fixed it. esp_video, esp_cam_sensor and esp_ipa
move together (`p4-body-firmware/src/idf_component.yml`); after changing them run `pio run -t clean` once,
or a stale build cache misses new include paths (`esp_flash_encrypt.h: No such file`).
The 61.x line (Arduino 4 / ESP-IDF 6, mbedtls 4) is a separate migration: the login and certificate code
uses mbedtls 3 functions.

## Pi Software Cleanup

Do not remove arbitrary Raspberry Pi packages or services. First inventory the
machine:

```bash
systemctl --type=service --state=running
systemctl list-unit-files --state=enabled
ps aux --sort=-%mem | head -30
docker ps -a
```

The only project process required for the current milestone is:

```text
pi-companion -> .venv/bin/companion
```

Do not remove networking, SSH, time synchronization, Docker, or Raspberry Pi
hardware services until their purpose is known. Review the inventory before
stopping or uninstalling anything unrelated to this project.
