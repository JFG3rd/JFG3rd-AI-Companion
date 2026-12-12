# Hardware

> **Verification status:** hardware facts below come from M5Stack documentation
> and the pinned library source. The bring-up log records what has now been
> verified on the physical unit. Items marked **UNVERIFIED** or **PENDING** still
> require confirmation (see the [bring-up checklist](#hardware-bring-up-checklist)).

## Components

| Part | Role | Notes |
|---|---|---|
| M5Stack StackChan (official "Kawaii" body, FCC ID 2AN3QM5ARXKCHN) with CoreS3 (ESP32-S3, 16 MB flash, 8 MB PSRAM) | Embodiment: face, eyes, head, radar reflex loop | Body adds 2 SCS0009 serial servos, 550 mAh battery, 12 RGB LEDs, IR, 3-zone touch, NFC, INA226 |
| HLK-LD2450 24 GHz mmWave radar | Real-time position of up to 3 people; mounted **upright** | UART, on the body display's **J1** (our unit, supplied cable) or the CoreS3 **PORT.C** (via a [Seeed Grove male-jumper cable](https://www.seeedstudio.com/Grove-4-pin-Male-Jumper-to-Grove-4-pin-Conversion-Cable-5-PCs-per-Pack.html)) |
| ESP32-P4X-Function-EV-Board v1.6 + 7" 1024×600 LCD | Body display (Milestone 1.2): body, emotions, info cards, 2 keycaps | See [Body display (ESP32-P4X)](#body-display-esp32-p4x) |
| 2 MP MIPI-CSI camera (the P4X EV board kit's: SC2336 or OV5647, both auto-detected; to confirm) | The body camera (M9): pictures for Claude, faces, presence | On the P4X board's CSI connector, fitted 2026-12-04; not used by the firmware yet. The head has its own camera (CoreS3 GC0308, 0.3 MP) |
| Raspberry Pi 5 (8 GB) | Orchestration: speech, conversation, memory, Claude API | Talks to StackChan and the body over Wi-Fi (WebSocket); ours: Debian 13 (trixie), Pironman 5 case, wired Ethernet (since 2026-11-29) |
| Microphone + speaker | Voice I/O | The body display's mic and speaker (option D), see [Audio architecture](#microphone--audio-architecture) |

## LD2450 connection: two options

The radar sits on the fixed base, facing the user. It can be wired to either device; the head firmware reads
both sources at once and uses whichever delivers frames, so there is nothing to configure.

| Build | Radar wired to | How the head gets the frames |
|---|---|---|
| **Without the body display** | the head's **PORT.C** (G17/G18), as described in this section | directly, UART2 |
| **With the ESP32-P4X body display** (our unit since 2026-09-25) | the P4X **J1 header**, see [Radar on the body display](#radar-on-the-body-display) | the body forwards every raw frame over UDP (RadarLink); the Pi is not involved |

The body option keeps the radar cable out of the head's servo joints. The rest of this section is the PORT.C
option.

The StackChan/CoreS3 design exposes PORT.C on G17/G18 as an expansion interface.

### Where PORT.C is on the StackChan

PORT.C is the **blue 4-pin HY2.0 (Grove-style) socket on the top of the head**.
Looking at the robot from the front (at the screen), the top of the head has, from
left to right:

1. **Black socket: PORT.B** (GPIO G9/G8). **Not this one.**
2. IR transmitter/receiver window (middle)
3. **Blue socket: PORT.C** (UART G17/G18). **Use this one.**

PORT.A (I²C, red socket) is low on the left side of the head, near the USB-C port. M5Stack colour-codes
its ports: A = red, B = black, C = blue.

Reference images (official M5Stack product photos):

| Labelled overview ("UART PORT.C" on top of the head) | Top of the head: black PORT.B (left), IR, blue PORT.C (right) |
|---|---|
| <a href="https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/1205/K151_stack_chan_main_pictures_01.webp"><img src="https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/1205/K151_stack_chan_main_pictures_01.webp" width="360" alt="StackChan labelled port overview"></a> | <a href="https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/1205/K151_stack_chan_main_pictures_11.webp"><img src="https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/1205/K151_stack_chan_main_pictures_11.webp" width="360" alt="StackChan head top view with PORT.B and PORT.C"></a> |

Sources: [M5Stack StackChan docs](https://docs.m5stack.com/en/StackChan) (images and PinMap),
[CoreS3 docs](https://docs.m5stack.com/en/core/CoreS3) (HY2.0-4P table).

### The LD2450 side

The LD2450 has **two equivalent connectors**. Use either one, but not both.
Pin names are printed on the board.

| LD2450 connector | Type | Pin order |
|---|---|---|
| Socket (end of the board) | 4-pin, **1.5 mm pitch** | 5V · Rx · Tx · GND (see the silkscreen) |
| Pin header (next to it) | 2 × 4, **2.0 mm pitch** | 5V, GND, Tx and Rx are labelled; the other pins (3.3V, PA9, DP, DM) must stay unconnected |

The LD2450 needs 5 V with more than 200 mA available (about 120 mA average). Its UART
runs at 3.3 V. Source: HLK-LD2450 instruction manual, section 4 "Hardware description",
Figure 4 (pin definition diagram) and Table 1. The manual is available from
[Hi-Link's LD2450 product page](https://www.hlktech.net/index.php?id=1157).

> **Connector mismatch (generic boards):** a Grove/HY2.0 plug (2.0 mm pitch) does
> **not** fit the LD2450's 1.5 mm socket, and standard 2.54 mm Dupont jumpers do
> not fit its 2.0 mm header reliably. Always go through an adapter cable.

### Our unit: LD2450 V1.1 with supplied jumper cable

The radar in this project is a **V1.1 board** ("V1.1" printed next to the antenna
connector; the socket end is marked "HLHN"). It came with:
- a 4-wire cable plugged into the 1.5 mm socket, ending in **2.54 mm female Dupont** plugs;
- a flat external antenna on a U.FL/IPEX connector. This is most likely the Bluetooth
  antenna used for configuration with Hi-Link's HLKRadarTool app. The UART path doesn't
  need it, but leave it connected and keep it away from metal and from the radar's front face.

| The unit with its supplied cable and antenna | Socket silkscreen: 5V · RX · TX · GND |
|---|---|
| <a href="docs/wiring/ld2450-v11-with-cable.jpg"><img src="docs/wiring/ld2450-v11-with-cable.jpg" width="300" alt="HLK-LD2450 V1.1 with supplied 4-wire Dupont cable and external IPEX antenna"></a> | <a href="docs/wiring/ld2450-v11-socket-pinout.jpg"><img src="docs/wiring/ld2450-v11-socket-pinout.jpg" width="400" alt="LD2450 socket close-up: black wire at 5V, red at RX, white at TX, yellow at GND"></a> |

**Supplied cable colours (verified from the silkscreen, see the close-up):**

| Supplied cable wire | LD2450 pin |
|---|---|
| **Black** | **5V** |
| **Red** | **RX** (radar input) |
| **White** | **TX** (radar output) |
| **Yellow** | **GND** |

> ⚠️ **This cable does not follow the Grove colour convention. Black is 5 V and yellow
> is ground.** Never connect by matching colours to the StackChan's Grove cable, or 5 V
> ends up on ground. Label the Dupont plugs (5V / RX / TX / GND) with tape before wiring.
> Before first power-up, you can confirm the mapping with a multimeter in continuity mode,
> power off. Each wire should beep against the matching labelled pad in the board-edge row
> **GND · PA9 · RX · TX · DP · DM**, or against the header pin labelled **5V**.

### Recommended cable: Seeed Studio Grove

**Use Seeed Studio Grove cables for every connection to the StackChan's ports.**
PORT.C is an M5Stack HY2.0-4P socket, which is mechanically identical to Seeed's Grove
connector (4 pins, 2.0 mm pitch, latching). Seeed cables:
- latch firmly into PORT.C, so they cannot shake loose while the head moves;
- use the standard Grove colours: black = GND, red = VCC (5 V on PORT.C), and yellow and white = signals.
  On PORT.C, yellow = G17 (TX) and white = G18 (RX).

For the LD2450, buy the cable with **male jumper pins on one end**. Its pins plug straight
into the female Dupont plugs of the radar's supplied cable: no soldering or crimping.

| Use | Seeed Studio product | Buy |
|---|---|---|
| **StackChan PORT.C → LD2450 cable (recommended)** | Grove - 4 pin Male Jumper to Grove 4 pin Conversion Cable (5 pcs, SKU 110990210) | [seeedstudio.com](https://www.seeedstudio.com/Grove-4-pin-Male-Jumper-to-Grove-4-pin-Conversion-Cable-5-PCs-per-Pack.html) |
| Future Grove modules (sensors etc.) on PORT.A/B/C | Grove - Universal 4 Pin Buckled Cable, 20 / 30 / 50 cm (5 pcs) | [20 cm](https://www.seeedstudio.com/Grove-Universal-4-Pin-Buckled-20cm-Cable-5-PCs-pack.html) · [30 cm](https://www.seeedstudio.com/Grove-Universal-4-Pin-Buckled-30cm-Cable-5-PCs-Pack.html) · [50 cm](https://www.seeedstudio.com/Grove-Universal-4-Pin-Buckled-50cm-Cable-5-PCs-Pack.html) |

Background: [Seeed Grove system overview](https://wiki.seeedstudio.com/Grove_System/).

Not suitable for the LD2450 on its own:
- **Grove to female jumper:** both ends are female. It would need male-to-male header pins in between, which is fiddly and loosens with head motion.
- **Grove to Grove:** only works if you cut one end off and crimp or solder pins.

**Length:** the radar sits on the fixed base, and PORT.C is on top of the moving head. The run is
the Seeed cable plus the radar's own supplied cable. Measure it with the head at its extremes
(yaw ±60°, pitch 0–25 firmware units, about 45° of real tilt) before fixing anything in place (see [Cable routing](#cable-routing-head-to-fixed-base)).

**Assembly:**
1. Tape-label the radar cable's plugs: black = 5V, red = RX, white = TX, yellow = GND.
2. Join the Seeed cable's male pins to them **by function, not colour**, using the table below.
   Yellow (G17) goes to the radar's **red** RX wire, not to yellow.
3. Secure the four joints so they can't pull apart, for example with heat-shrink over the joints or a dab of hot glue.
4. With the power off, plug the Grove end into the **blue PORT.C** socket on top of the head.

### Wire-by-wire mapping

| StackChan PORT.C / Seeed Grove cable wire | CoreS3 signal | Direction | LD2450 pin | Our LD2450 cable wire |
|---|---|---|---|---|
| Black | GND | ─ | **GND** | **Yellow** |
| Red | 5 V | → | **5V** | **Black** |
| Yellow | G17 = **ESP32 TX** | → | **RX** | **Red** |
| White | G18 = **ESP32 RX** | ← | **TX** | **White** |

TX goes to RX in both directions (crossover). Nothing else is connected.

```
StackChan PORT.C (Seeed Grove male-jumper)     HLK-LD2450 V1.1 supplied cable
  black  GND        ─────────────────────────   yellow  GND
  red    5V         ─────────────────────────   black   5V
  yellow G17 (TX)   ────────────────────────►   red     RX
  white  G18 (RX)   ◄────────────────────────   white   TX
```

### Cable routing: head to fixed base

The radar is mounted on the fixed body/base (see [LD2450 mounting](#ld2450-mounting-decided)),
but PORT.C is on the **moving head**. The cable therefore crosses both servo joints:
- Leave enough slack for the full firmware range: yaw ±60° and pitch 0–25 (about 45° of real tilt)
  (`Config.h` soft limits). Then check by hand, **with the power off**, that the
  head can reach every limit without pulling the cable tight.
- Run the cable down the back of the head, and clip it to the base close to
  the yaw axis, so it twists instead of wrapping around the body.
- Add strain relief at both ends so servo motion never pulls on a connector.
- Keep the cable away from the radar's front face.

> **Correction to the original project brief:** the brief listed
> "GPIO17 / RX ← LD2450 TX, GPIO18 / TX → LD2450 RX". That is **reversed**.
> Per the CoreS3 documentation G17 is TX and G18 is RX, so **LD2450 TX goes to
> G18** and **LD2450 RX goes to G17**. The firmware uses the documented
> assignment (`include/Config.h`: `RADAR_RX_PIN = 18`, `RADAR_TX_PIN = 17`).
> If data never arrives, crossed TX/RX is the first thing to check; fix it in
> the wiring, not by silently editing the pins.

### UART configuration

| Setting | Value |
|---|---|
| Baud | 256000 |
| Format | 8 data bits, no parity, 1 stop bit (8N1) |
| ESP32-S3 UART controller | UART2 (`RADAR_UART_NUM`), because UART1 is the servo bus |
| RX buffer | 2048 bytes (roughly 2 s of LD2450 output) |
| Frame | `AA FF 03 00` + 3 × 8-byte targets + `55 CC` (30 bytes), about 10 frames/s |

`RadarTracker` receives the serial instance and pins through `RadarSerialConfig`,
so no UART number is baked into the radar code.

### Voltage levels

- LD2450 supply: **5 V** from the PORT.C red wire.
- LD2450 UART logic: **3.3 V TTL**, so it connects directly to ESP32-S3 GPIO. No level shifter is needed.
- Never connect 5 V to G17/G18.

### LD2450 mounting (decided)

The LD2450 is mounted on the **fixed body/base**, not on the moving head (ours: a temporary mount beside the
head, upright, until the case is designed).
Radar coordinates are therefore in the body frame and do not change when the
head turns, so the tracking loop needs no head-yaw compensation. If the sensor is
ever moved onto the head, target positions would have to be rotated by the
current yaw before use.

**Mount the module upright** (found on the unit, 2026-11-30): antenna side facing the user, the board
standing on its short edge. With its long edge horizontal, the radar still measured distance well but hardly
any sideways position (a 1.3 m sideways step showed as about 20 cm, one side not at all). Upright, a
guided test read big steps as −49 cm / 0 / +60 to +67 cm and a walk as a smooth +67 → −68 cm at 1 m.
Keep the antenna side clear; a few cm of air from the display or the case is enough.

**Firmware 2.14.25112412** (updated with Hi-Link's HLKRadarTool app, multi-target and close detection on):
- The update set the UART to **9600 baud**, and the app could not set it back (it shows no current rate,
  its baud menu does nothing). The body handles both now:
  - it tries 256000, 115200, 57600, 38400, 230400, 460800, 9600 and 19200 by itself while bytes arrive but
    no frames do (or frames stop), and logs the rate it finds;
  - found at another rate than 256000, it switches the radar once over the same cable with Hi-Link's
    command frames (`FD FC FB FA` … `04 03 02 01`): open settings `0x00FF`, baud rate `0x00A1` = 7
    (256000), restart `0x00A3`. The radar keeps the rate. Firmware 2.14 answers "open settings" with an
    unusual status (`0x0301`) but opens them. Done on the unit 2026-12-01: 9600 → 256000, 11.7 frames/s.
- A person standing still is reported with **frozen coordinates** (the same x/y frame after frame); the old
  firmware jittered. The radar calibration accepts that. The head's attention still treats a track that
  never moves for 30 s as a reflection (`static_after_ms`): a person sitting still may need that rule
  revisited.

### LD2450 coordinate convention (calibrated on the unit, not by hand)

The LD2450 reports `y` as the distance in front of the sensor and `x` as lateral; which physical side is +x
depends on how the module is mounted, and the module may be turned and sit beside the head. The head
therefore applies a saved **radar calibration** (`radar_cal`: left/right sign, aim angle, offset from the
head, height) to every target, so everything downstream sees **+x = the robot's right, +y = ahead, origin
under the head's yaw axis**, the head and gaze convention. The guided routine measures it (UsersManual,
"Calibrating the Radar"). Until one is saved, the build default `RADAR_X_SIGN` (+1) applies with no aim or
offset.

## Power considerations

- **CoreS3 5 V port output (verified in source, UNVERIFIED on hardware).**
  StackChan-BSP's `M5StackChan.begin()` calls `M5.begin()` with M5Unified's
  default config, where `output_power = true`. M5Unified 0.2.23
  (`Power_Class::setExtOutput` → `_core_s3_set_ext_output`, which covers
  `board_M5StackCoreS3` and `board_M5StackChan`) then turns on the CoreS3 5 V
  boost for the external ports. It does this **only when the 5 V bus is not
  already externally powered**, which prevents back-feeding USB or body power.
  - The firmware therefore does **not** call `M5.Power.setExtOutput()` itself.
  - `HardwareInit` logs the resulting state at boot (`ext5V(port)=on|off/external`).
- **LD2450 supply budget.** The LD2450 datasheet specifies a 5 V supply, and
  HiLink recommends a source that can deliver at least 200 mA. Check the
  datasheet revision for your module. On USB power this is comfortable. On the
  550 mAh body battery, the radar, display, Wi-Fi, and servos share the budget.
  Measure it with `getBatteryCurrent()` (INA226) during bring-up.
- **Servo power** (VM EN) is switched by the PY32 IO expander. The BSP enables it in `begin()`.
- Use the **body's USB-C** port for power and data during development (M5Stack recommends it).

## Servo interface (StackChan-BSP facts)

Facts from reading **m5stack/StackChan-BSP @ `8d4d6fc`** (v1.1.0, MIT), the
commit pinned in `platformio.ini`. Re-check them whenever that pin changes.

| Item | Pinned-BSP behaviour |
|---|---|
| Servos | 2 × Feetech **SCS0009** serial-bus servos: ID 1 = yaw, ID 2 = pitch |
| Bus | `SCSCL` on **UART1**, **1 Mbaud**, **TX G6 / RX G7** (`servo_init()`) |
| Units | 0.1°. Yaw −1280…+1280 (±128°), pitch 0…900 (0–90°). On our unit (2026-12-07) pitch 84 points straight up and the pitch hits its end stop at 85, so the firmware stops at 84 |
| Raw mapping | 1 raw step = 0.3125°. Zero positions stored in NVS (`servo/zero_pos_1`, `zero_pos_2`; defaults 460 / 620) |
| Direction | Measured on our unit (2026-09-25): BSP **+yaw = robot's right**, +pitch = **up**. (Reading the source had suggested +yaw = left; the hardware says otherwise.) |
| `move(yaw, pitch, speed)` | Speed 0…1000, mapped to spring stiffness 10…650 with critical damping |
| `lookAtNormalized(x, y)` | x ∈ [−1, 1] → full yaw range. y ∈ [−1, 1] → pitch range **0…900** (y = −1 is pitch 0, not "centre") |
| Motion task | FreeRTOS `motion_task`, priority 10, 20 ms period (50 Hz), spring-animates each servo and writes positions |
| Boot | `Servo::init()` reads the current position, then **disables torque**, so the head does not move at boot |
| Auto torque release | **On by default:** torque drops whenever a servo is at rest. **Disabled** by our `HardwareInit` |
| Auto angle sync | **On by default:** every new target first reads the physical angle over the bus (blocking). **Disabled** by our `HardwareInit`. `StackChanHeadActuator` re-enables it for exactly one move after the head was limp |
| Continuous rotation | Yaw only (`rotateX`). Not used by this project |

**Project convention** (all code outside the actuator uses it):
- `yaw_deg > 0` = the robot's **right**; `pitch_deg > 0` = **up**; units are degrees.
- `StackChanHeadActuator` alone converts to BSP units and sign, using `HEAD_YAW_BSP_SIGN = +1` and `HEAD_PITCH_BSP_SIGN = +1`, both **VERIFIED** on 2026-09-25 (the yaw sign was −1 until the first head test showed it turning the wrong way).

**One motion path:**
- Only `MotionController` → `StackChanHeadActuator` calls `M5StackChan.Motion`.
- The BSP itself has no idle or random motion. Flashing this firmware replaces the factory application entirely, so no factory behaviour can move the servos.
- Nothing moves at boot unless the firmware is built with `-DBOOT_SERVO_SELF_TEST=1`.

Soft limits (`Config.h`): yaw ±60°, pitch 0–25 (gestures only, e.g. the tantrum: up to 45, the ceiling), neutral pitch 0 (set on 2026-09-25 on our unit). **The pitch unit is not a real degree:** at 45 the face pointed at the ceiling and 25 looks like roughly 45° of tilt, so the StackChan's pitch linkage appears to about double the servo angle. Yaw looks 1:1. Measuring the real scale (phone level app) belongs to the calibration routine planned in Milestone 2.

## Pin ownership

The definitive allocation. Update this table in the same change as any pin
edit in `Config.h`.

| GPIO | Owner | Function | Source |
|---|---|---|---|
| G0 | Audio | I2S MCLK (ES7210 / AW88298) | CoreS3 docs |
| G1, G2 | *free* | PORT.A (SCL G1, SDA G2), external I2C | CoreS3 docs |
| G3 | Display | LCD CS | CoreS3 docs |
| G4 | microSD | SD CS | CoreS3 docs |
| G5 | StackChan body | IR transmitter | BSP example `IR/Send` |
| **G6** | **Servo bus** | **SCS UART1 TX** | BSP `servo_init()` |
| **G7** | **Servo bus** | **SCS UART1 RX** | BSP `servo_init()` |
| G8, G9 | *free* | PORT.B | CoreS3 docs |
| G10 | StackChan body | IR receiver | BSP example `IR/Receive` |
| G11, G12 | Internal I2C | SCL G11, SDA G12 (see devices below) | CoreS3 docs |
| G13 | Audio | I2S data **in** from ES7210 microphones | CoreS3 docs |
| G14 | Audio | I2S data **out** to AW88298 speaker amp | CoreS3 docs |
| G15, G16 | Camera | GC0308 data | CoreS3 docs |
| **G17** | **LD2450** | **PORT.C, radar UART TX (→ LD2450 RX)** | CoreS3 docs, `Config.h` |
| **G18** | **LD2450** | **PORT.C, radar UART RX (← LD2450 TX)** | CoreS3 docs, `Config.h` |
| G33 | Audio | I2S WS / LRCK | CoreS3 docs |
| G34 | Audio | I2S BCK | CoreS3 docs |
| G35 | Display / SD | LCD DC and SD MISO (shared) | CoreS3 docs |
| G36 | Display / SD | SPI SCK | CoreS3 docs |
| G37 | Display / SD | SPI MOSI | CoreS3 docs |
| G38 | Camera | HREF | CoreS3 docs |
| G39–G42 | Camera | GC0308 data | CoreS3 docs |
| G45 | Camera | PCLK | CoreS3 docs |
| G46 | Camera | VSYNC | CoreS3 docs |
| G47, G48 | Camera | GC0308 data | CoreS3 docs |
| USB | Console | USB-CDC serial (`Serial`), flashing | board definition |

**Head camera (GC0308, 2026-12-06):** DVP on G39–G42, G15, G16, G48, G47 (D0–D7), VSYNC G46, HREF G38, PCLK G45; no
XCLK (the board's own clock), power from the AXP2101's ALDO3 (switched on by M5GFX); SCCB at 0x21 on the internal
bus. The internal bus (port 1) is opened as Arduino's `Wire1` before `M5StackChan.begin()`, so the camera's SCCB
(ESP-IDF `esp_cam_sensor`) and M5GFX share it; the camera opens and closes only from the main loop, where M5 also
uses the bus (they are not locked against each other). The firmware uses ESP-IDF's camera stack (the DVP
controller, `esp_cam_sensor`, `esp_new_jpeg`), not esp32-camera, which cost ~20 KB of internal RAM. The
framework's GC0308 driver offers only 640 × 480 YUYV; its pixel clock is halved (register 0x28 = 0x10, ~8 frames a
second), or the DMA into PSRAM lost bytes (torn frames) while the display and Wi-Fi used PSRAM too. Its field of
view for eye contact is `CAM_HFOV_DEG` / `CAM_VFOV_DEG` in `Config.h` (62° × 48° assumed; to be measured: a face at
a known angle on the Head live view with the face boxes).

**Internal I2C devices (G11/G12):**

| Address | Device | Where |
|---|---|---|
| 0x34 | AXP2101 PMIC | CoreS3 |
| 0x36 | AW88298 speaker amp | CoreS3 |
| 0x38 | FT6336U touch | CoreS3 |
| 0x40 | ES7210 microphone codec | CoreS3 |
| 0x51 | BM8563 RTC | CoreS3 |
| 0x58 | AW9523B IO expander | CoreS3 |
| 0x69 | BMI270 IMU | CoreS3 |
| 0x41 | INA226 battery monitor | StackChan body |
| 0x50 | ST25R3916 NFC | StackChan body |
| 0x68 | Si12T touch | StackChan body |
| 0x6F / 0x71 | PY32 IO expander (servo power, RGB LEDs) | StackChan body |

UART controllers:
- UART0: unused. The console is USB-CDC.
- UART1: servo bus (BSP).
- UART2: LD2450.

## Microphone / audio architecture

Audio I/O is a configuration choice (`pi-companion/config/config.yaml`:
`audio.input` and `audio.output`). **Chosen in M4: option D with the body's own mic** (output built and
verified 2026-10-03; the mic follows in slice B). The other options stay possible:

| Option | Input | Output | Pros | Cons |
|---|---|---|---|---|
| **A** (default) | USB mic on the Pi | Speaker on the Pi | Lowest latency, simplest pipeline, the ESP32 stays free for animation | Voice doesn't come from the robot; separate devices |
| **B** | StackChan dual mics (ES7210) | StackChan 1 W speaker (AW88298) | Self-contained robot; lip-sync is local | Audio streamed both ways over Wi-Fi: latency, jitter, ESP32 load |
| **C** | USB mic on the Pi | StackChan speaker | Voice comes from the robot; mic can sit close to the user | TTS audio must be streamed to the ESP32 |
| **D** (preferred, M4) | USB mic on the Pi, or the StackChan mics | Body display speaker (ES8311 + 3 W NS4150B, already connected) | Louder and fuller than the head's 1 W speaker; the body is always powered; keeps audio load off the head | TTS streamed to the P4 over Wi-Fi; mouth movement then needs a mouth/viseme stream to the head |

For every option, lip-sync on the StackChan is driven by a mouth-amplitude or
viseme stream (the `mouth` message, implemented in M4: amplitude levels timed to the body's playback).
In options B and C it could come from local playback instead.

## Body display (ESP32-P4X)

Firmware: [`p4-body-firmware/`](p4-body-firmware/). Its hardware plumbing is copied from the author's
[SpectraLab-P4](https://github.com/JFG3rd/SpectraLab-P4), which is verified on both board variants below;
the gotchas that still apply are in [`p4-body-firmware/CLAUDE.md`](p4-body-firmware/CLAUDE.md).

### Board variants and how to tell them apart

| Board | P4 silicon | PlatformIO env | Upload | Role |
|---|---|---|---|---|
| **ESP32-P4X-Function-EV-Board v1.6** | rev v3.x (400 MHz) | `esp32-p4x-evboard` (default) | **esptool only** | The body board |
| ESP32-P4-Function-EV-Board v1.5.2 | rev v1.x (360 MHz); ours is v1.3, USB serial `30:ED:A0:E2:20:DC` | `esp32-p4-evboard` | esp-builtin (OpenOCD) | Goes back to SpectraLab; the env keeps building |

Rev 3 is a breaking major revision: an image for one will not boot on the other. `tools/check_chip_rev.py`
reads the chip over esptool before every upload and refuses a mismatch. Identify a board with
`esptool --port <port> read-mac` ("Chip is ESP32-P4 (revision vX.Y)") or from the boot log.

- **Never flash the P4X through OpenOCD** (esp-builtin): on rev 3 it writes corrupt flash and the board
  boot-loops with "Checksum failure". The env pins `upload_protocol = esptool`.
- After some esptool/OpenOCD sessions the P4X keeps rebooting into ROM download mode ("waiting for
  download"). Only the physical **RST** button or a power cycle clears it.
- Manual download mode: hold **BOOT**, press **RST**, release BOOT.

Both boards: 32 MB HEX PSRAM at 200 MHz, 16 MB flash, Wi-Fi through the on-board **ESP32-C6** over SDIO
(ESP-Hosted). The C6 on both boards has been reflashed to slave **2.12.9**, matching `esp_hosted 2.12.9`
in the firmware; the boot log must not show "Version mismatch" (per SpectraLab's `KNOWN_GOOD.md`, P4X MAC
`e8:f6:0a:e7:6f:cb`).

### Ports, display and power

- The StackChan head is usually on USB at the same time, so **always name the port** (`--upload-port`,
  `--port`); `python3 p4-body-firmware/tools/list_p4_ports.py` shows which port is which. On 2026-09-25 the
  head was `/dev/cu.usbmodem1101` and the v1.5.2 `/dev/cu.usbmodem2101`; numbers change with the USB topology.
- 7" 1024×600 MIPI-DSI LCD (EK79007) on the LCD adapter board, reverse ribbon. GPIO27 = LCD reset,
  GPIO26 = backlight (LEDC PWM; never reset or force this pin, or brightness stops working). Touch: GT911 on
  the board I2C (GPIO 7/8); its address can latch at 0x5D or 0x14, and the firmware probes both.
- The LCD panel has **no hardware `swap_xy`**, so portrait (600×1024) is LVGL software rotation. The rotation
  is a setting (device console); it is decided at bring-up by measuring fps in both orientations.
- Power the P4 board and the LCD adapter (its own USB into adapter J1) from **separate 5 V USB feeds**; one
  multi-port supply is fine. The Pi 5 needs its own 5 V / 5 A supply.
- **Camera** (fitted 2026-12-04, M9): the 2 MP MIPI-CSI camera on the board's CSI connector. Its SCCB shares
  the touch I2C pads (GPIO 7/8): starting the camera kills touch until the pads are reclaimed, so the
  bring-up must keep touch working.

### Radar on the body display

The LD2450's supplied cable ends in 2.54 mm female Dupont plugs, which fit the P4X J1 header directly. **Wire
it with both P4X USB cables unplugged.** The board labels J1 by GPIO name; all four pins are in the label line
that starts `5V 5V GND 37 38 22 …` (the same row as the Talk key's `22`):

| LD2450 wire (our cable) | Radar pin | J1 label (pin no.) | Signal |
|---|---|---|---|
| black | 5V | `5V` (pin 2 or 4) | 5 V |
| white | TX | `4` (pin 18) | GPIO4, P4 UART1 RX |
| red | RX | `5` (pin 16) | GPIO5, P4 UART1 TX |
| yellow | GND | `GND` right after `4` (pin 20) | ground |

GPIO4/5 are the external-JTAG pins, free because this board is debugged over USB. The body forwards each
valid frame (38-byte UDP datagram) to the head that subscribed last; see PROTOCOL.md, "Device-to-device: radar
link". The device console shows the radar status, the rate and the subscribed head.

### Keycaps (Seeed Grove-Mech Keycap × 2)

MX switch + SK6805 RGB LED per key, wired to the J1 header. **Power them from 3V3 only:** the switch ties
SIG1 straight to VCC and P4 GPIOs are not 5 V tolerant. Each key needs its own pins.

| Key | Switch SIG1 (active HIGH) | LED SIG2 (SK6805) | Function |
|---|---|---|---|
| Key 1 "Talk" | GPIO22 | GPIO21 | click = talk / pay attention (`button talk click`); **hold 2 s = restart** (works even if the UI hangs) |
| Key 2 "Privacy" | GPIO20 | GPIO6 | click toggles privacy (`button` + `privacy` to the Pi); long press is reported as `button privacy long_press` |

**Wiring, wire by wire.** Each keycap comes with a Grove cable (red, black, yellow, white). On our unit the
two Grove cables go to a small stripboard, and a 6-wire jumper cable runs from there to J1. The colours in
brackets are that jumper cable's wires.

```text
Both keycaps:
  VCC  (Grove cable: RED)    -> (purple) J1 3V3   (pin 1 or 17)
  GND  (Grove cable: BLACK)  -> (blue)   J1 GND   (any)

Key 1 "Talk" (click = talk / pay attention, hold 2 s = restart the body):
  SIG1 (Grove cable: YELLOW) -> (yellow) J1 GPIO22   (switch,       J1 pin 12)
  SIG2 (Grove cable: WHITE)  -> (green)  J1 GPIO21   (RGB LED data, J1 pin 11)

Key 2 "Privacy" (click = privacy on/off, long press reported to the Pi):
  SIG1 (Grove cable: YELLOW) -> (orange) J1 GPIO20   (switch,       J1 pin 13)
  SIG2 (Grove cable: WHITE)  -> (white)  J1 GPIO6    (RGB LED data, J1 pin 15)
```

The red and black wires of both keys share the stripboard's 3V3 and GND strips. The numbers on the
connector label in the first photo are the 6-pin jumper's positions and the GPIO (or 3.3V/GND) each one goes to.

![Keycap stripboard, front: the two Grove sockets and the 6-pin jumper to J1](docs/wiring/keycaps-p4-connector-front.jpg)

![Keycap stripboard, back: the soldered strips](docs/wiring/keycaps-p4-stripboard-back.jpg)

LED colours are a local reflex, never waiting on the Pi: Pi connected = the Talk key **blue** and the
Privacy key **green**, **amber** = joining Wi-Fi or connecting to the Pi, **purple** = setup access point, **dim white** = no network at all. Key 2 is
**red** while privacy is on, whatever the link does. Brightness is capped at 64/255.

Pins to avoid on this board: 7/8 (I2C), 9–13 (I2S), 14–19 (SDIO to the C6), 24/25 (USB), 26/27 (LCD),
37/38 (console UART), 39–44 (SD card), 54 (C6 reset), and every RMII pad of the on-board Ethernet PHY
(23, 28–36, 39–54). GPIO 20/21/22 are the only J1 pins with no alternate function; GPIO 6 has only SPI2_HOLD.

### Body display bring-up checklist (Slice D)

Every step is **UNVERIFIED** until done; record results in the log below.

0. **Identify the chip:** `esptool --port <p4-port> read-mac` shows revision v3.x (P4X). The boot log shows
   the C6 slave with no "Version mismatch".
1. **Flash and boot:** `pio run -d p4-body-firmware -e esp32-p4x-evboard -t upload --upload-port <p4-port>`,
   then `pio device monitor -d p4-body-firmware -e esp32-p4x-evboard --port <p4-port>`. Expect
   `StackChan body display 0.1.0 starting`, 32 MB PSRAM and 16 MB flash in the boot log.
2. **Display:** the body (torso, arms, heart) top left and the status bar along the bottom appear; backlight on. Try rotation 0 and 90
   (device console → restart); both are supported, the setting follows the chosen 3D model.
3. **Touch:** tapping the heart, torso and each arm logs the right region, in the chosen rotation.
4. **Animation without network:** the heart beats and the body breathes at ≥ 30 fps (status bar).
5. **Wi-Fi:** first boot opens the setup AP `StackChan-Body-XXXX` (password on the screen); the portal at
   `http://192.168.4.1/` joins the router. Then `http://stackchan-body-xxxx.local/` shows the console.
6. **Pi link:** set the Pi host in the console. `devices` on the Pi lists the body; the status bar shows
   `Pi ✓` with an RTT; key LEDs turn green.
7. **Emotion:** `emotion happy` changes the body in under 200 ms.
8. **Card:** `body show Hello!` shows a card; it expires after its ttl or goes with `body clear`.
9. **Touch to the Pi:** tapping the heart logs a `touch` on the Pi.
10. **Keys:** a Talk click appears on the Pi; Privacy toggles the red LED and `body status` on the Pi;
    holding Talk for 2 s restarts the board.
11. **Resilience:** stop the Pi: the body keeps animating, LEDs go amber, and it reconnects when the Pi is
    back. The real head keeps working at the same time.

### Body display bring-up log

| Date | Item | Result |
|---|---|---|
| 2026-09-25 | v1.5.2 identification (read-only boot log) | Chip rev v1.3, 32 MB PSRAM OK, 16 MB flash, C6 slave matches (no "Version mismatch"). Not the body board. |
| 2026-09-25 | Firmware builds | ✅ Both envs build (`esp32-p4x-evboard`, `esp32-p4-evboard`); 25 native BodyModel tests pass. Nothing flashed yet. |
| 2026-09-25 | Step 0: P4X identified | ✅ VERIFIED. `/dev/cu.usbmodem2101`, ESP32-P4 rev v3.2, MAC `e8:f6:0a:e7:6f:cb`. C6 identified as esp32c6 in SDIO streaming mode, **no "Version mismatch"**. The head was on `/dev/cu.usbmodem1101`. |
| 2026-09-25 | Step 1: flash and boot | ✅ VERIFIED. esptool upload with the revision check passing. Boot: 32 MB PSRAM at 200 MHz (memory test OK), GD flash in DIO mode, app 0.1.0, GT911 at 0x5D, both keycaps up. The only error is the expected `swap_xy is not supported by this panel`. |
| 2026-09-25 | Step 4: animation cost | ✅ VERIFIED in landscape (rotation 0): 4 ms per frame at rest, 6–10 ms while the arms move, 21 ms worst, i.e. well above 30 fps. The frames/s figure counts only frames that changed (~10/s at rest). Portrait not yet measured. |
| 2026-09-25 | Step 5: Wi-Fi and console | ✅ VERIFIED. Joins the router in ~0.6 s after the C6 is up, reusing SpectraLab's saved networks and static IP from NVS. The console answers at the IP and at `stackchan-body-6fcb.local`. |
| 2026-09-25 | Steps 6–8: Pi link, emotion, card | ✅ VERIFIED against `companion` running on the Mac (the Pi's companion was not running): session in seconds, RTT 20–130 ms, `emotion` moves the body on the next frame, `body show` acked and shown (`screen: card`), `body clear` acked. |
| 2026-09-25 | Step 11: resilience | ✅ VERIFIED with the Mac companion stopped for 20 s: backoff 0.5 → 1 → 2 → 4 → 8 → 10 s, rendering continued, reconnect and new session when it came back. Head in parallel not yet tested. |
| 2026-09-25 | Observation: AP fallback after an esptool probe | Once, after `list_p4_ports.py` reset the board through esptool, the body did not rejoin the router and opened its setup AP; a normal reset joined at once. Cause not captured. Avoid probing a running body; if it happens, press RST. The setup password contains the **digit 0**, never the letter O. |
| 2026-09-25 | Steps 3, 9, 10: touch, touch to the Pi, keys | ✅ VERIFIED. Taps, long presses and swipes arrive on the Pi with the right region (heart, torso, arms, none); Talk clicks and Privacy clicks/long presses arrive; holding Talk 2 s restarts the body and it is back in session ~5 s later. Found and fixed: the old box hit test called empty space right of the body `arm_right`; privacy did not survive a restart (now stored in NVS). |
| 2026-09-25 | Layout changes after the first look | Status bar moved to the bottom; the screen-right arm stopped short of its hand (the line object clipped its round end; fixed). Body now fixed top left under the head, thinner, neck at the top edge; cards to its right; long texts full screen with the body hidden. Frame times with the new layout: 3.6–7.5 ms average, 14 ms worst. |
| 2026-09-25 | Step 12 (LEDs) | ✅ VERIFIED by eye: both keys green while connected to the Pi; Key 2 red with privacy on. |
| 2026-09-25 | Portrait (rotation 90) | First try boot-looped: the rotation buffer took the internal DMA RAM that the ESP-Hosted SDIO pool needs (`HS_MP: mempool create failed`, assert). Fixed by putting the display buffers in PSRAM when rotated; a boot-loop guard now falls back to landscape after two early crashes. ✅ VERIFIED after the fix: boots, joins Wi-Fi, session in 5 s; 4–5 ms per frame at rest, 16.9 ms average and 27 ms worst with the arms moving and a card (≥ 37 fps). Landscape stays the default; the choice is a console setting. |
| 2026-09-25 | Radar on the body display | ✅ VERIFIED. LD2450 on J1 (5V, GND, GPIO4 ← TX, GPIO5 → RX): `OK` at 11.9 frames/s, 3030 valid, 0 invalid on first power-up. The head subscribed by broadcast and receives the frames over UDP: `radar OK 11 Hz`, source `body`, 5075 datagrams, **0 lost, 0 late**; one target at ~0.5 m. The Pi side sees `radar: OK` through the head's `presence` as before. |
| 2026-09-30 | With the head against the real Pi | ✅ VERIFIED. The companion runs on the Raspberry Pi as a systemd user service. Both devices connect by the Pi's mDNS name; `ping all` 5–33 ms; a combined face + body look and an emotion acked by both. After a Pi reboot the service and both sessions came back on their own within seconds. Both devices on fixed addresses outside the router's DHCP pool. |
| 2026-10-01 | Ownership and self-test (step 7) | ✅ VERIFIED: `look 0.5 0` → `MANUAL_GAZE`, the head turns ~30° to the robot's right (seen by the user); `auto` → `AUTO_TRACK`, the head holds that pose (torque on, no drift); `selftest` → `CALIBRATION`: centre, −20° (robot's left), +20°, centre, 10° up, centre in ~8 s, smooth (seen by the user), then back to `AUTO_TRACK` at neutral. |
| 2026-10-01 | Several people (step 11), first try | ⚠️ INCONCLUSIVE: the user and a nurse stood in front of the robot, but in a 10-minute recording two targets showed up in only 34 of 1191 samples (~15 s at 12:48, one of them 3.2 m away to the right, ~1 s at 12:47). The LD2450 tends to drop people who stand still and to report ghosts; Milestone 2 tracking must coast through dropouts. Repeat with two people moving slowly. |
| 2026-10-01 | Diagnostics under load (step 12) | ✅ VERIFIED over ~4.6 h (head up since the morning flash): 181,154 valid radar frames, **0 invalid, 0 resyncs**, 10.9 Hz; link: 0 dropped either way. |
| 2026-10-01 | Link resilience with head and body (step 13) | ✅ VERIFIED: the Pi's companion stopped for 20 s. Both devices saw it within 5 s; the body kept animating (10–12 fps, no restart), the head's radar kept counting frames; after the restart the head was back in ≤ 5 s and the body in ≤ 10 s without help. |
| 2026-10-01 | Radar calibration on the unit (step 10) | ⚠️ SUPERSEDED (2026-11-30: the radar was remounted upright; calibration is now by walking a line). Done from the body's touchscreen at 1 m (the hospital room has no room for 1.5 m): left/right **normal** (`x_sign` +1), aim **4.1°** to the robot's left, radar **11 cm right of and 24 cm in front of** the head (height not set). Check walk: the front mark reads x ≈ −3 cm, y ≈ 0.97 m; the robot's right gives +x, its left −x. The side steps were short (31 cm / 11 cm), so the aim is good to a few degrees; re-run with full 70 cm steps for more. Learned on the way: the LD2450 reports reflections as extra targets (a steady one at x +1.65 m, y 2.6 m in this room), so the routine picks the plausible spot instead of demanding a single target. |
| 2026-10-01 | Body offline 24 min (AP fallback) | During the radar calibration the body restarted (Talk key) and stayed off the network from 08:15 to 08:39. Cause found in `net_mgr`: a known network missing from the boot scan was given up at once, and once in the setup-AP fallback the body never tried its networks again until the next restart (also the 2026-09-25 "AP fallback" observation). Fixed: a missing network gets the normal retry budget, and the fallback retries the known networks every 30 s while nobody is on the setup AP. The body now reports why it started (`reset_reason` in `body_state` and `/api/status`; the Pi logs `body started after: …`), since core dumps are off. Note: **opening the body's USB serial port restarts it** (`CHIP_USB_UART_RESET`), so reading its log costs a restart. |
| 2026-11-30 | Body update over Wi-Fi crashes | ✅ FIXED. The body crashed seconds into receiving an image, three times: `assert failed: sdio_rx_get_buffer sdio_drv.c:953`. In SDIO streaming mode ESP-Hosted 2.12.9 grows one receive buffer to whatever the C6 has queued, and that internal DMA allocation failed (about 89 KB internal RAM free). The old image kept running each time. Pausing audio and radar alone did not help. Fixed with `CONFIG_ESP_HOSTED_MEMPOOL_PREFER_SPIRAM=y` (those buffers come from PSRAM). Verified: 2.1 MB in about 7 s, new image kept after it reached Wi-Fi. **Don't switch the host to packet or max-size mode**: the C6 slave runs streaming mode, and a mismatch makes the body assert at every boot (`SDIO mode mismatch`, a restart loop until reflashed over USB). |

## Warnings

- **Check the TX/RX crossover before powering the radar** (see the table above). Wrong wiring won't damage 3.3 V lines, but no data will arrive.
- **Keep fingers clear during the first servo test.** The yaw servo is a 360°-capable feedback servo. The firmware clamps to ±60°, but the direction sign is unverified.
- Don't hand-turn the head while torque is enabled.
- Don't run `selftest` on battery with the radar attached until the current draw has been measured.
- The LD2450's radar face must not be covered by metal. Mount it upright, facing the user, as close to the head as practical.
- `include/secrets.h` holds Wi-Fi and OTA credentials. It's gitignored; never commit it.
- The body's setup-AP password is derived from its MAC and printed in its boot log and on its screen. Never copy it into the docs.
- Keycaps on the P4 board: 3V3 only (see [Keycaps](#keycaps-seeed-grove-mech-keycap--2)).

## Bring-up log (our unit)

Results recorded during bring-up. Items here are **VERIFIED** on this physical unit.

| Date | Item | Result |
|---|---|---|
| 2026-09-24 | USB flash (step 1) | ✅ VERIFIED. esptool detects ESP32-S3 (QFN56) rev v0.2, 16 MB flash, USB-Serial/JTAG on `/dev/cu.usbmodem…` (VID:PID 303A:1001). Upload succeeds at 921600 baud. |
| 2026-09-24 | Board detection | ✅ VERIFIED. M5Unified reports `board=27` = `board_M5StackChan`. |
| 2026-09-24 | PORT.C 5 V output | ✅ VERIFIED in software: log shows `ext5V(port)=on` on USB power. Still measure it with a multimeter at step 8. |
| 2026-09-24 | Device identity | `stackchan-d4d44d` (MAC 80:45:6b:4d:d4:d4). Battery 4.16 V at boot. |
| 2026-09-24 | Servo zero calibration | ✅ Factory calibration present in NVS: **yaw (ID 1) = 463**, **pitch (ID 2) = 608** (BSP defaults: 460 / 620). It survives normal flashing. |
| 2026-09-24 | Display / StatusView (step 2) | ✅ VERIFIED. Status text, colours and radar plot render correctly. `AUTO_TRACK`, `hd hold (limp)`. |
| 2026-09-24 | USB power draw | 5.1 V / 0.6 A (about 3 W) while idle with the display on, probably including battery charging. |
| 2026-09-24 | Main loop without Wi-Fi/radar | ✅ Runs. `radar NO_DATA` every 5 s. Wi-Fi retries with placeholder credentials (`NO_AP_FOUND`), as expected. |
| 2026-09-24 | Wi-Fi and device portal | ✅ VERIFIED. StackChan connected on the private LAN; portal reports Wi-Fi and RSSI. The portal had to start after Wi-Fi initialization to avoid a FreeRTOS queue assertion. |
| 2026-09-24 | Raspberry Pi WebSocket link | ✅ VERIFIED. The Pi runs `pi-companion`; portal reports `Pi link: Connected`. The Pi clock required correction before HTTPS package installation. |
| 2026-09-25 | LD2450 wiring | ✅ Radar now wired to the body display and forwarded to the head over UDP (see [Body display bring-up log](#body-display-bring-up-log)); `radar OK 11 Hz` on the head. PORT.C stays free. |
| 2026-09-25 | Servo safety at boot (step 3) | ✅ VERIFIED. After flashing, the head stays limp (`torque: False`) and still until the first command. |
| 2026-09-25 | Head direction (step 6) | Pitch sign ✅ correct (+ = up); 10° looks slightly up, 25° a clear tilt. **Yaw sign was wrong:** `head 30 25` turned to the robot's left. `HEAD_YAW_BSP_SIGN` flipped to +1 and the head reflashed: ✅ VERIFIED, `head 30 0` now turns to the robot's right. Neutral pitch set to 0° (10° looked tilted up), looks level; fine-tune later. |
| 2026-09-25 | OTA (step 14) | ✅ VERIFIED: the tantrum firmware went over Wi-Fi (`cores3_ota`). |
| 2026-09-30 | Pi link on the real Pi (step 5, again) | ✅ VERIFIED against the Pi's companion service, by mDNS name (`PI_HOST` = `<pi-hostname>.local`). Step 8 (PORT.C power) is not needed while the radar is on the body display. Step 10 (radar geometry) is next, done by the calibration routine. |

> ⚠️ **Never run a full flash erase** (`pio run -t erase`, or "Erase" in M5Burner). It wipes the NVS partition,
> including the factory servo zero calibration above, and the BSP falls back to its defaults (pitch would be
> about 12 steps × 0.3125° ≈ 3.75° off). Normal uploads (`-t upload` and OTA) do not touch NVS. If the
> values are ever lost, restore them to the numbers in this table.

## Hardware bring-up checklist

Do these in order. Each step builds on the previous one. Record the results and
update this file (remove the **UNVERIFIED** marks) as you confirm them.

0. **Before anything is powered: label the radar wires.** Using [Our unit: LD2450 V1.1](#our-unit-ld2450-v11-with-supplied-jumper-cable),
   tape-label the Dupont plugs (black = 5V, red = RX, white = TX, yellow = GND) and optionally confirm with a
   continuity test. Leave the radar **disconnected** until the radar step of this checklist.
1. **USB and flash.** Connect the body's USB-C, run `pio run -d stackchan-firmware -e cores3 -t upload`, then `pio device monitor -d stackchan-firmware -e cores3`.
   - *Expect:* boot log `StackChan firmware 0.1.0, device stackchan-xxxxxx` and `HardwareInit: board=… ext5V(port)=…`.
2. **Display.** The status screen appears with firmware version, `WiFi CONNECTING`, `RADAR NO_DATA`, and a radar fan on the right.
3. **Servo safety at boot.** The head does **not** move at boot and stays limp (`hd hold (limp)`).
4. **Wi-Fi.** With `include/secrets.h` filled in, the screen shows `WiFi OK -xxdBm` and an IP address.
5. **Pi link.** Start `companion` on the Pi. The screen shows `Pi OK` with an RTT, and the Pi logs `session with stackchan-…`. `status` in the console shows `connected: True`.
6. **Head direction (sign check).**
   - Hold the body, then run `head 0 10 0.2`. Expect a small, slow move to neutral.
   - Run `head 15 10 0.2`. The head must turn to the **robot's right**. If it turns left, flip `HEAD_YAW_BSP_SIGN`.
   - Run `head 0 25 0.2`. The head must tilt **up**. If it tilts down, flip `HEAD_PITCH_BSP_SIGN`.
   - Check `neutral pitch` (`head 0 10`) looks level. If not, adjust `HEAD_NEUTRAL_PITCH_DEG`.
7. **Ownership.**
   - `look 0.5 0` → `MANUAL_GAZE`: the head turns about 30° right.
   - `auto` → `AUTO_TRACK`: the head holds its pose.
   - `selftest` → a slow centre-left-right-centre-up-centre sequence.
8. **LD2450 power.** Power off. Connect the LD2450 to PORT.C per the table and power on.
   - Measure 5 V at the LD2450 VCC pin on USB power and on battery (unplugged).
   - Note whether the log says `ext5V(port)=on`.
9. **Radar data.** The screen shows `RADAR OK ~10Hz`, `ok` rising, and `rx` rising.
   - `rx` rising with `ok` at 0 means wrong baud or noise.
   - `rx` at 0 means TX/RX are swapped or there's no power.
10. **Radar geometry.** With the radar upright and its ruler offsets entered, run the radar calibration
    (UsersManual, "Calibrating the Radar"): walk the line twice as prompted and save. Then check: standing about 1.5 m in front of the face shows `targets 1` with `X ≈ 0` and
    `Y ≈ 1500 mm` (status screen and panel); stepping to the **robot's right** makes X positive.
11. **Three targets.** With 2–3 people, all appear on the plot and the nearest is highlighted as active.
12. **Diagnostics under load.** Run `diag` on the Pi: `invalid_frames` and `resync_count` should stay near 0 over a few minutes of normal use.
13. **Link resilience.** Stop `companion` on the Pi. The screen shows `Pi DISCONNECTED` while radar, display, and head stay responsive. Restart it: the link recovers automatically with backoff.
14. **OTA.**
    - Set `OTA_PASSWORD`, flash over USB once, then run `STACKCHAN_OTA_HOST=<ip> STACKCHAN_OTA_PASSWORD=… pio run -d stackchan-firmware -e cores3_ota -t upload`.
    - *Expect:* `OTA UPDATE xx%` on screen, radar paused, head holding, then a reboot and a reconnect.
15. **Battery current.** Note idle vs. selftest current (`M5StackChan.getBatteryCurrent()`) for the power budget.
