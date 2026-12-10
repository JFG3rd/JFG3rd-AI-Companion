// Central hardware + behaviour configuration for the StackChan firmware.
// Every pin, baud rate, rate and threshold lives here. Do not scatter
// hardware constants through the source. Pin changes must be reflected in
// HARDWARE.md (pin ownership table) in the same commit.
#pragma once

#include <cstddef>
#include <cstdint>

// Build-flag overridable (platformio.ini: -DBOOT_SERVO_SELF_TEST=0 to keep the head limp at start)
// Homing at start (user, 2026-12-07): the self-test glides from where the head rests to the centre, looks left,
// right and up, and reads the servos back after each step (a miss is logged and shown in /api/status).
#ifndef BOOT_SERVO_SELF_TEST
#define BOOT_SERVO_SELF_TEST 1
#endif

namespace config {

// ------------------------------------------------------------------ identity
constexpr const char* FIRMWARE_VERSION = "0.1.0";
// The head's name on the network (user, 2026-12-04): DHCP host name, mDNS (<name>.local, also the OTA
// name) and NetBIOS; what the FRITZ!Box and Windows show. At most 15 characters. The protocol's
// device_id stays stackchan-xxxxxx.
constexpr const char* DEVICE_NAME = "JFGRobotHead";
constexpr const char* DEVICE_ID_PREFIX = "stackchan";  // + last 3 MAC bytes

// ------------------------------------------------------------------ LD2450 radar
// Two supported wirings; the firmware listens to both, nothing to configure:
//   without the body display: the radar on PORT.C (the UART values below);
//   with the ESP32-P4X body display: the radar on the P4X J1 header, frames
//   forwarded over UDP (shared/firmware/RadarLink; ports there). This keeps the
//   radar cable out of the servo joints.
// M5Stack CoreS3 docs: PORT.C = G17 (TX, yellow wire), G18 (RX, white wire), 5 V.
// NOTE: an earlier project brief had RX/TX reversed. These values are authoritative.
constexpr int RADAR_UART_NUM             = 2;       // UART controller; UART1 is the BSP servo bus
constexpr int RADAR_RX_PIN               = 18;      // CoreS3 RX  <- LD2450 TX
constexpr int RADAR_TX_PIN               = 17;      // CoreS3 TX  -> LD2450 RX
constexpr uint32_t RADAR_BAUD            = 256000;  // 8N1 (set in RadarSerialConfig)
constexpr size_t RADAR_RX_BUFFER_BYTES   = 2048;    // driver RX buffer (~2.3 s of LD2450 output)
constexpr size_t RADAR_MAX_BYTES_PER_POLL = 512;    // bound the work done per loop pass
constexpr uint32_t RADAR_STALE_MS        = 500;     // no valid frame for this long => STALE
// Sensor mounting / axis sign (UNVERIFIED until hardware bring-up, see HARDWARE.md)
constexpr int RADAR_X_SIGN               = 1;

// ------------------------------------------------------------------ servo bus (owned by StackChan-BSP)
// Documentation only: the BSP hard-codes these in M5StackChan::servo_init().
constexpr int SERVO_BUS_TX_PIN       = 6;
constexpr int SERVO_BUS_RX_PIN       = 7;
constexpr uint32_t SERVO_BUS_BAUD    = 1000000;

// ------------------------------------------------------------------ loop rates (Hz; 0 = every loop pass)
// Independent on purpose: sensor acquisition never waits on servo or display timing.
constexpr float RADAR_READ_RATE_HZ                  = 0.0f;  // drain UART whenever bytes are available
constexpr float RADAR_PROCESS_RATE_HZ               = 20.0f; // status, frame rate, target selection
constexpr float PRESENCE_TELEMETRY_OCCUPIED_RATE_HZ = 5.0f;
constexpr float PRESENCE_TELEMETRY_EMPTY_RATE_HZ    = 1.0f;
constexpr float GAZE_UPDATE_RATE_HZ                 = 30.0f;
constexpr float HEAD_UPDATE_RATE_HZ                 = 50.0f; // servo poses along the smooth path; the BSP animates at 50 Hz (25 until 2026-12-06)
constexpr float DISPLAY_UPDATE_RATE_HZ              = 5.0f;  // status screen
constexpr float FACE_RATE_HZ                        = 30.0f; // face checks; it only redraws when something changed
constexpr float TOUCH_POLL_RATE_HZ                  = 30.0f; // M5.update(): the screen tap
// The head's 12 RGB LEDs: green while the Pi listens, else the hair's (or helmet's) colour, dimmed.
constexpr float LISTEN_FACE_INTENSITY   = 0.6f;  // curious while listening, thinking while transcribing
constexpr float THINK_GESTURE_INTENSITY = 0.4f;  // the small head tilt while it thinks
constexpr uint32_t LED_LISTENING_RGB                = 0x00FF40;
constexpr uint32_t LED_BRIGHTNESS_PCT               = 40;
// A touch on top of the head this short (or shorter) is a tap = the Talk key.
constexpr uint32_t TOP_TAP_MAX_MS                   = 1500;
// Shorter touches are not taps: the sensor sent taps nobody made (2026-12-01), likely short blips.
constexpr uint32_t TOP_TAP_MIN_MS                   = 80;
// The top sensor's sensitivity 1..16 (the Si12T's type low levels 0-7, then type high levels 0-7;
// the BSP documents "high" as more sensitive; that higher levels are too is assumed). Set from the
// panel (top_touch) and saved. 13 = high / level 4, the BSP's earlier default; M5Stack's original
// firmware uses 4 (low / level 3), which missed light taps (2026-12-01).
constexpr int TOP_TOUCH_DEFAULT                     = 13;
constexpr uint32_t STATUS_ON_TAP_MS                 = 10000; // a tap shows the status screen this long
constexpr float WEBSOCKET_TELEMETRY_RATE_HZ         = 1.0f;  // periodic `state` + `diag`
constexpr uint32_t LINK_PING_INTERVAL_MS            = 2000;  // StackChan->Pi ping for RTT display
constexpr uint32_t POWER_READ_INTERVAL_MS           = 5000;  // USB input and batteries (state.power), main loop

// ------------------------------------------------------------------ head camera (CoreS3 GC0308, 2026-12-06)
// DVP pins (CoreS3 schematic; M5's own CoreS3 camera example). The GC0308 runs on the board's own clock
// (M5GFX reads its ID at start without one), so no XCLK pin; its power (AXP2101 ALDO3) is switched on by
// M5GFX. SCCB on the internal I2C bus (port 1, SDA G12 / SCL G11), shared with M5 (HardwareInit).
constexpr int CAM_PIN_PCLK  = 45;
constexpr int CAM_PIN_VSYNC = 46;
constexpr int CAM_PIN_HREF  = 38;
constexpr int CAM_PIN_D0    = 39;
constexpr int CAM_PIN_D1    = 40;
constexpr int CAM_PIN_D2    = 41;
constexpr int CAM_PIN_D3    = 42;
constexpr int CAM_PIN_D4    = 15;
constexpr int CAM_PIN_D5    = 16;
constexpr int CAM_PIN_D6    = 48;
constexpr int CAM_PIN_D7    = 47;
constexpr int INTERNAL_I2C_PORT = 1;   // M5Unified's In_I2C port on the CoreS3
constexpr int INTERNAL_I2C_SDA  = 12;
constexpr int INTERNAL_I2C_SCL  = 11;
constexpr uint32_t INTERNAL_I2C_HZ = 400000;
constexpr int CAM_JPEG_QUALITY_PHOTO = 85;  // fmt2jpg: 1..100
constexpr int CAM_JPEG_QUALITY_LIVE  = 60;
constexpr uint32_t CAM_LIVE_INTERVAL_MS = 200;  // ~5 frames a second
constexpr uint32_t CAM_SETTLE_MS = 700;         // after opening: the auto exposure settles
// The camera task (the JPEG encoding) on core 1 beside the main loop, at its priority (round-robin), 2026-12-09:
// on core 0 it pushed the network, Wi-Fi, web server and screen past 100 % while the eye-contact stream ran
// (core 0 ~35 % idle without it), so core 0's idle task starved for 30 s: task-watchdog resets every minute.
constexpr int CAM_TASK_CORE          = 1;
constexpr uint32_t CAM_TASK_PRIORITY = 1;
// Eye contact (M9 slice 2): the Pi finds faces in the head camera's live view (lib/EyeContact).
// The head camera's view in the head's own commanded degrees, measured on the unit (`vision fov`,
// 2026-12-07: 52.4 across from yaw steps; 33.4 / 31.5 high from pitch steps in two runs). Taller than
// the 4:3 picture would give (40): the camera sits above and in front of the tilt axis, so a tilt also
// shifts it, and a commanded pitch degree moves the picture like ~1.2 real ones at arm's length. These
// are what eye contact needs: how far a face moves in the picture per degree the head is told to move.
constexpr float CAM_HFOV_DEG = 52.0f;
constexpr float CAM_VFOV_DEG = 33.0f;
constexpr float CAM_X_SIGN   = 1.0f;    // +1: image right is the robot's right
constexpr float EYE_GATE_DEG = 15.0f;   // a face further than this from the radar target is someone else
constexpr float EYE_MAX_CORR_DEG = 10.0f;
// Pitch: the radar has no height (a face is assumed FACE_RISE_DEFAULT_MM above the eyes, ~19 deg at 1 m), so
// the camera decides how high to look, up to the head's 90 (user, 2026-12-07: it stopped at ~35 deg).
constexpr float EYE_GATE_PITCH_DEG     = 75.0f;
constexpr float EYE_MAX_CORR_PITCH_DEG = 75.0f;
constexpr uint32_t EYE_HOLD_MS = 1000;  // a face this old no longer counts
constexpr size_t LOG_RING_BYTES = 32 * 1024;  // the recent log in PSRAM (GET /api/log, the panel's Logs page)
constexpr uint32_t RADAR_LOG_INTERVAL_MS            = 5000;  // radar diagnostics to serial log

// ------------------------------------------------------------------ head (project convention: +yaw = right, +pitch = up)
// StackChan-BSP convention: +yaw = left (CCW seen from above), +pitch = up, units 0.1 deg.
constexpr int HEAD_YAW_BSP_SIGN      = 1;   // VERIFIED 2026-09-25: +1 turns the head to the robot's right
constexpr int HEAD_PITCH_BSP_SIGN    = 1;   // VERIFIED 2026-09-25: + tilts the head up
constexpr float HEAD_YAW_MIN_DEG     = -60.0f;  // soft limits, inside the BSP's (+/-128 yaw, 0..90 pitch; the
                                                // unit's pitch hits its end stop at 85)
constexpr float HEAD_YAW_MAX_DEG     = 60.0f;
constexpr float HEAD_PITCH_MIN_DEG   = 0.0f;
constexpr float HEAD_GESTURE_PITCH_MAX_DEG = 84.0f;  // gestures (tantrum): never below the everyday limit
constexpr float ANGRY_TANTRUM_INTENSITY    = 0.85f;  // "angry" at or above this also plays the tantrum
// Emotions that move the head too (M7, 2026-12-07): from this strength up, "surprised" recoils (also a
// poke that wakes it) and "curious" tilts the head. 0 or more than 1: never.
constexpr float SURPRISED_RECOIL_INTENSITY = 0.4f;
constexpr float CURIOUS_TILT_INTENSITY     = 0.4f;
constexpr float SPEECH_LOOK_AWAY_INTENSITY = 0.5f;  // the look aside as it starts to speak (16 deg at 1)
// Lip-sync (`mouth` from the Pi while the body speaks)
constexpr uint32_t MOUTH_HOLD_MS  = 200;    // no level for this long: the mouth closes
constexpr float MOUTH_OPEN_S      = 0.035f; // time constant opening
constexpr float MOUTH_CLOSE_S     = 0.08f;  // and closing (a little slower, as lips are)
constexpr float MOUTH_MAX_OPEN    = 0.75f;  // level 1 opens this far (1 = the surprised "O")
// The head tilts up to 84 (user, 2026-12-07: "90 degrees up is a pitch of 84 (hits the end at 85)": 84
// commanded points it straight at the ceiling; 90 pushed the servo against its end stop). 2026-12-06: 90;
// 25 until then, from a 2026-09-25 test.
constexpr float HEAD_PITCH_MAX_DEG   = 84.0f;
constexpr float HEAD_NEUTRAL_YAW_DEG   = 0.0f;
constexpr float HEAD_NEUTRAL_PITCH_DEG = 0.0f;   // 2026-09-25: 10 looked tilted up; 0 = factory zero (fine-tune later)
constexpr float HEAD_DEADZONE_DEG    = 0.5f;
constexpr float HEAD_DEFAULT_SPEED   = 0.4f;     // 0..1 (maps to BSP 0..1000)
constexpr float SELFTEST_SPEED       = 0.3f;
constexpr float SELFTEST_MISS_WARN_DEG = 4.0f;  // a servo further than this from a step's pose: warned
constexpr uint32_t SELFTEST_STEP_MS  = 2000;  // a 40 deg swing at 45 deg/s, eased, then read back

// ------------------------------------------------------------------ gaze (normalized look target -> direction)
constexpr float GAZE_FIELD_YAW_DEG   = 60.0f;  // x = +/-1 => +/-60 deg from neutral
// The gaze pad / `look` (2026-12-06): y = +1 is the head's full tilt up, y = -1 looks 20 deg down (the eyes do
// that; the head stops at level). Until then +/-20 both ways, so the pad's upper half reached only 20.
constexpr float GAZE_FIELD_PITCH_DEG      = 84.0f;  // y = +1 => straight up (HEAD_PITCH_MAX_DEG)
constexpr float GAZE_FIELD_PITCH_DOWN_DEG = 20.0f;  // y = -1 => 20 deg down (eyes only)
constexpr float GAZE_SPEED           = 0.5f;

// --- Attention and gaze (Milestone 2; SpatialAttention and GazeController hold the rest) ---
constexpr int16_t FACE_RISE_DEFAULT_MM   = 350;    // people's faces above the robot's eyes ("somewhat above")
constexpr float GAZE_EYE_RANGE_YAW_DEG   = 25.0f;  // the eyes cover this much before the head must turn
constexpr float GAZE_EYE_RANGE_PITCH_DEG = 15.0f;
constexpr uint32_t GAZE_HEAD_LAG_MS      = 350;    // the head starts this long after the eyes (150 until 2026-12-06)
// Eyes first (user, 2026-12-06): the eyes cover this much before the head turns at all (3 deg until then);
// inside the eyes' range (GAZE_EYE_RANGE_*), so the face never looks strained.
constexpr float GAZE_DEADZONE_DEG        = 10.0f;  // yaw
constexpr float GAZE_DEADZONE_PITCH_DEG  = 7.0f;
// Smooth head moves (lib/MotionController HeadTrajectory, 2026-12-06): the head eases in and out instead of
// starting with a jolt (the BSP's spring alone did that at every move).
constexpr bool HEAD_SMOOTH               = true;
constexpr float HEAD_ACCEL_DEG_S2        = 400.0f;
constexpr float HEAD_JERK_DEG_S3         = 3000.0f;
constexpr float GAZE_SPEED_MIN           = 0.15f;
constexpr float GAZE_SPEED_MAX           = 0.6f;
constexpr float GAZE_HEAD_RATE_DEG_S     = 150.0f; // estimated head speed at speed 1.0 (tune on the unit)
constexpr float GAZE_RETURN_SPEED        = 0.2f;   // easing back to neutral when everyone has left
// With "follow people" on, the head goes back to following this long after the last manual
// command (look/head from the panel's gaze pad or sliders, the console).
constexpr uint32_t MANUAL_RELEASE_MS     = 60000;

// --- Idle behaviour (Milestone 3): the face gets drowsy, then sleeps, when nobody interacts ---
constexpr uint32_t IDLE_DROWSY_AFTER_MS  = 5u * 60u * 1000u;
constexpr uint32_t IDLE_ASLEEP_AFTER_MS  = 15u * 60u * 1000u;
// Sleepy (the Pi's sleepy emotion, or drowsy/asleep): the head holds still; a poke on its screen (or the
// body's) wakes it with a surprised look this long, then the mood the Pi last set (2026-12-05).
constexpr uint32_t WAKE_SURPRISE_MS        = 1500;
constexpr float WAKE_SURPRISE_INTENSITY    = 0.8f;

// ------------------------------------------------------------------ networking
constexpr const char* WS_PATH             = "/stackchan";
constexpr uint32_t WS_RECONNECT_MIN_MS    = 500;
constexpr uint32_t WS_RECONNECT_MAX_MS    = 10000;  // exponential backoff cap
constexpr uint32_t WS_HEARTBEAT_INTERVAL_MS = 5000;  // WebSocket-level ping (dead link detection)
constexpr uint32_t WS_HEARTBEAT_TIMEOUT_MS  = 3000;
constexpr uint8_t WS_HEARTBEAT_FAILURES     = 2;
constexpr size_t WS_TX_RING_BYTES         = 8192;
constexpr size_t WS_RX_RING_BYTES         = 8192;
constexpr int NET_TASK_CORE               = 0;      // Arduino loop() runs on core 1
constexpr int SCREEN_TASK_CORE            = 0;      // drawing runs beside the loop, not inside it
constexpr uint32_t SCREEN_TASK_STACK      = 8192;
constexpr uint32_t SCREEN_TASK_PRIORITY   = 2;      // below the network task (3)
constexpr uint32_t NET_TASK_STACK         = 12288;  // TLS to the Pi (M1.4)
constexpr uint32_t NET_TASK_PRIORITY      = 3;
constexpr uint16_t OTA_PORT               = 3232;

// ------------------------------------------------------------------ display
constexpr uint8_t DISPLAY_BRIGHTNESS      = 128;
constexpr float RADAR_PLOT_RANGE_MM       = 6000.0f;

}  // namespace config
