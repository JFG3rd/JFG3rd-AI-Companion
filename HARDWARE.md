# Hardware

> **Verification status:** everything below comes from M5Stack documentation and
> from reading the pinned library source. **None of it has been physically
> tested yet.** Items marked **UNVERIFIED** must be confirmed during hardware
> bring-up (see the [bring-up checklist](#hardware-bring-up-checklist)).

## Components

| Part | Role | Notes |
|---|---|---|
| M5Stack StackChan (official "Kawaii" body, FCC ID 2AN3QM5ARXKCHN) with CoreS3 (ESP32-S3, 16 MB flash, 8 MB PSRAM) | Embodiment: face, eyes, head, radar reflex loop | Body adds 2 SCS0009 serial servos, 550 mAh battery, 12 RGB LEDs, IR, 3-zone touch, NFC, INA226 |
| HLK-LD2450 24 GHz mmWave radar | Real-time position of up to 3 people | UART, on CoreS3 **PORT.C** |
| Raspberry Pi 5 | Orchestration: speech, conversation, memory, Claude API | Talks to StackChan over Wi-Fi (WebSocket) |
| Microphone + speaker | Voice I/O | Location configurable, see [Audio architecture](#microphone--audio-architecture) |

## LD2450 connection (PORT.C)

The StackChan/CoreS3 design exposes PORT.C on G17/G18 as an expansion
interface. PORT.C will be used for the LD2450. Physical connector accessibility
and 5 V power behavior will be verified on the actual unit during hardware
bring-up.

| CoreS3 PORT.C (HY2.0-4P) | Wire colour | CoreS3 function | → | HLK-LD2450 pin |
|---|---|---|---|---|
| GND | Black | Ground | → | GND |
| 5V | Red | 5 V supply | → | VCC (5 V) |
| G17 | Yellow | **ESP32 TX** | → | **RX** |
| G18 | White | **ESP32 RX** | ← | **TX** |

Source: M5Stack CoreS3 docs, HY2.0-4P table: *PORT.C: GND / 5V / G17 / G18, Black / Red / Yellow / White*, G17 = TX, G18 = RX.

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

### LD2450 coordinate convention (UNVERIFIED)

The firmware reports LD2450 coordinates unchanged apart from `RADAR_X_SIGN`
(default `+1`):
- `y_mm` is the distance in front of the sensor.
- `x_mm` is lateral.

Which physical side is +x depends on how the module is mounted. Confirm it
during bring-up by standing to the robot's right and checking the sign, then set
`RADAR_X_SIGN` so that **+x = the robot's right**. That matches the head and
gaze convention.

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
| Units | 0.1°. Yaw −1280…+1280 (±128°), pitch 0…900 (0–90°) |
| Raw mapping | 1 raw step = 0.3125°. Zero positions stored in NVS (`servo/zero_pos_1`, `zero_pos_2`; defaults 460 / 620) |
| Direction | BSP +yaw = **left** (CCW seen from above), +pitch = **up** |
| `move(yaw, pitch, speed)` | Speed 0…1000, mapped to spring stiffness 10…650 with critical damping |
| `lookAtNormalized(x, y)` | x ∈ [−1, 1] → full yaw range. y ∈ [−1, 1] → pitch range **0…900** (y = −1 is pitch 0, not "centre") |
| Motion task | FreeRTOS `motion_task`, priority 10, 20 ms period (50 Hz), spring-animates each servo and writes positions |
| Boot | `Servo::init()` reads the current position, then **disables torque**, so the head does not move at boot |
| Auto torque release | **On by default:** torque drops whenever a servo is at rest. **Disabled** by our `HardwareInit` |
| Auto angle sync | **On by default:** every new target first reads the physical angle over the bus (blocking). **Disabled** by our `HardwareInit`. `StackChanHeadActuator` re-enables it for exactly one move after the head was limp |
| Continuous rotation | Yaw only (`rotateX`). Not used by this project |

**Project convention** (all code outside the actuator uses it):
- `yaw_deg > 0` = the robot's **right**; `pitch_deg > 0` = **up**; units are degrees.
- `StackChanHeadActuator` alone converts to BSP units and sign, using `HEAD_YAW_BSP_SIGN = -1` and `HEAD_PITCH_BSP_SIGN = +1`. **UNVERIFIED** until the first head test.

**One motion path:**
- Only `MotionController` → `StackChanHeadActuator` calls `M5StackChan.Motion`.
- The BSP itself has no idle or random motion. Flashing this firmware replaces the factory application entirely, so no factory behaviour can move the servos.
- Nothing moves at boot unless the firmware is built with `-DBOOT_SERVO_SELF_TEST=1`.

Soft limits (`Config.h`): yaw ±60°, pitch 0–45°, neutral pitch 10° (**UNVERIFIED**; the right neutral depends on the stored zero calibration).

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
`audio.input` and `audio.output`, each `pi` or `stackchan`). The code arrives in
Milestone 5; the design keeps all three options open:

| Option | Input | Output | Pros | Cons |
|---|---|---|---|---|
| **A** (default) | USB mic on the Pi | Speaker on the Pi | Lowest latency, simplest pipeline, the ESP32 stays free for animation | Voice doesn't come from the robot; separate devices |
| **B** | StackChan dual mics (ES7210) | StackChan 1 W speaker (AW88298) | Self-contained robot; lip-sync is local | Audio streamed both ways over Wi-Fi: latency, jitter, ESP32 load |
| **C** | USB mic on the Pi | StackChan speaker | Voice comes from the robot; mic can sit close to the user | TTS audio must be streamed to the ESP32 |

For every option, lip-sync on the StackChan is driven by a mouth-amplitude or
viseme stream (`mouth` message, reserved). In options B and C it can come from
local playback instead.

## Warnings

- **Check the TX/RX crossover before powering the radar** (see the table above). Wrong wiring won't damage 3.3 V lines, but no data will arrive.
- **Keep fingers clear during the first servo test.** The yaw servo is a 360°-capable feedback servo. The firmware clamps to ±60°, but the direction sign is unverified.
- Don't hand-turn the head while torque is enabled.
- Don't run `selftest` on battery with the radar attached until the current draw has been measured.
- The LD2450's radar face must not be covered by metal. Mount it upright, facing the user, as close to the head as practical.
- `include/secrets.h` holds Wi-Fi and OTA credentials. It's gitignored; never commit it.

## Hardware bring-up checklist

Do these in order. Each step builds on the previous one. Record the results and
update this file (remove the **UNVERIFIED** marks) as you confirm them.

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
10. **Radar geometry.** Stand about 1.5 m in front. The screen should show `targets 1` with `Y ≈ 1500 mm`. Step to the **robot's right**: X must become positive. If it goes negative, set `RADAR_X_SIGN = -1`.
11. **Three targets.** With 2–3 people, all appear on the plot and the nearest is highlighted as active.
12. **Diagnostics under load.** Run `diag` on the Pi: `invalid_frames` and `resync_count` should stay near 0 over a few minutes of normal use.
13. **Link resilience.** Stop `companion` on the Pi. The screen shows `Pi DISCONNECTED` while radar, display, and head stay responsive. Restart it: the link recovers automatically with backoff.
14. **OTA.**
    - Set `OTA_PASSWORD`, flash over USB once, then run `STACKCHAN_OTA_HOST=<ip> STACKCHAN_OTA_PASSWORD=… pio run -d stackchan-firmware -e cores3_ota -t upload`.
    - *Expect:* `OTA UPDATE xx%` on screen, radar paused, head holding, then a reboot and a reconnect.
15. **Battery current.** Note idle vs. selftest current (`M5StackChan.getBatteryCurrent()`) for the power budget.
