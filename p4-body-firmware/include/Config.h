// Central configuration for the body display firmware. Rates, timings and
// defaults live here, not scattered through the source. Keycap pins are
// Kconfig options (components/panel_button/Kconfig.projbuild); display pins
// come from the board support package. Pin changes go into HARDWARE.md in the
// same commit.
#pragma once

#include <cstddef>
#include <cstdint>

namespace config {

// ------------------------------------------------------------------ identity
constexpr const char* FIRMWARE_VERSION = "0.1.0";  // keep in step with CMakeLists.txt PROJECT_VER
constexpr const char* DEVICE_ID_PREFIX = "body";    // + last 3 MAC bytes

// ------------------------------------------------------------------ Pi link
constexpr const char* PI_PATH           = "/stackchan";  // same path as the head; role comes in hello
constexpr uint32_t PI_RECONNECT_MIN_MS  = 500;           // backoff doubles up to the max
constexpr uint32_t PI_RECONNECT_MAX_MS  = 10000;
constexpr uint32_t PI_CONNECT_TIMEOUT_MS = 5000;         // give up on one attempt after this
constexpr int WS_PING_INTERVAL_S        = 5;             // WebSocket-level keepalive
constexpr int WS_PONG_TIMEOUT_S         = 10;            // no pong for this long => reconnect
constexpr size_t PI_TX_RING_BYTES       = 8192;
constexpr size_t PI_RX_RING_BYTES       = 8192;
constexpr uint32_t LINK_PING_INTERVAL_MS = 2000;         // protocol ping for the RTT shown on screen

// ------------------------------------------------------------------ LD2450 radar (optional)
// With the body display the radar is wired here instead of the head (no cable
// through the servo joints); RadarBridge forwards its frames to the head over
// UDP. J1 header: 5V = pin 4, GND = pin 20, pin 18 = GPIO4 (P4 RX <- radar TX),
// pin 16 = GPIO5 (P4 TX -> radar RX). GPIO4/5 are the external-JTAG pins, free
// because this board is debugged over USB. Nothing connected = nothing sent.
constexpr int RADAR_UART_NUM            = 1;
constexpr int RADAR_RX_PIN              = 4;
constexpr int RADAR_TX_PIN              = 5;
constexpr uint32_t RADAR_BAUD           = 256000;  // 8N1
constexpr int RADAR_RX_BUFFER_BYTES     = 2048;
constexpr uint32_t RADAR_STALE_MS       = 500;
constexpr uint32_t RADAR_LOG_INTERVAL_MS = 10000;
constexpr uint32_t RADAR_TASK_STACK     = 4096;
constexpr unsigned RADAR_TASK_PRIORITY  = 5;   // above the app: a frame is forwarded within ~20 ms
constexpr int RADAR_TASK_CORE           = 0;

// ------------------------------------------------------------------ loop rates (Hz)
constexpr float RENDER_RATE_HZ      = 30.0f;  // body animation; bring-up target >= 30 fps
constexpr float STATUS_RATE_HZ      = 4.0f;   // status bar text
constexpr float NET_POLL_RATE_HZ    = 10.0f;  // Wi-Fi link state -> LEDs, Pi link
constexpr float BODY_STATE_RATE_HZ  = 1.0f;   // body_state telemetry
constexpr float WEB_SNAPSHOT_RATE_HZ = 4.0f;  // copy for /api/status
constexpr float TOUCH_MAX_RATE_HZ   = 5.0f;   // protocol limit for `touch`
constexpr int MAX_INBOUND_PER_TICK  = 8;
constexpr float ANGRY_TANTRUM_INTENSITY = 0.85f;  // "angry" at or above this also plays the huff (as the head)
// Sleepy holds the body still; a touch on the screen wakes it: surprised this long, then neutral (as the
// head; the Pi then wakes the head as well, 2026-12-05).
constexpr uint32_t WAKE_SURPRISE_MS        = 1500;
constexpr float WAKE_SURPRISE_INTENSITY    = 0.8f;
// The upper body dips a few pixels (happy, excited, a surprise's hop; the neck stretches, the head stays put).
// Each dip step redraws the torso: off if the render time measured on the unit is too high (2026-12-11).
// The modern robot never dips (its egg sits on a stand).
constexpr bool BODY_BOUNCE                 = true;

// ------------------------------------------------------------------ OTA, log
// A firmware from an upload must reach Wi-Fi this soon after boot, or the
// bootloader goes back to the previous one.
constexpr uint32_t OTA_PROBATION_MS = 90000;
// The log kept in PSRAM for the device console (/api/log).
constexpr size_t LOG_RING_BYTES = 16 * 1024;
// A failed upload's notice stays this long, then the body comes back.
constexpr uint32_t OTA_FAILED_SHOW_MS = 6000;
// The keycap LEDs are written again this often even without a change: writes made while the body
// started were lost on the unit (2026-12-01: both keys dark until a key press changed them).
constexpr uint32_t KEY_LED_REFRESH_MS = 3000;

// ------------------------------------------------------------------ body menu
constexpr uint32_t MENU_IDLE_CLOSE_MS   = 60000;   // closes by itself after this long untouched
constexpr float MENU_RADAR_RANGE_MM     = 6000.0f; // plot range, as on the head's status screen
constexpr uint32_t MENU_SAVE_DELAY_MS   = 1000;    // a slider is saved this long after it stops moving

// ------------------------------------------------------------------ radar card (calibration)
constexpr float CAL_RADAR_RANGE_MM  = 2500.0f;  // the plot beside a radar card: the calibration line is 1-1.5 m away
constexpr float RADAR_PLOT_RATE_HZ  = 10.0f;    // the LD2450's own frame rate

// ------------------------------------------------------------------ tasks
// The LVGL port task runs at priority 4; the app stays below it so rendering
// is never starved, and takes the LVGL lock with a timeout (a missed frame,
// never a stall).
constexpr uint32_t APP_TASK_STACK      = 8192;
constexpr unsigned APP_TASK_PRIORITY   = 3;
constexpr int APP_TASK_CORE            = 1;
constexpr uint32_t APP_TICK_MS         = 5;
constexpr uint32_t LINK_TASK_STACK     = 6144;
constexpr unsigned LINK_TASK_PRIORITY  = 3;
constexpr int LINK_TASK_CORE           = 0;
constexpr uint32_t LVGL_LOCK_TIMEOUT_MS = 10;

// ------------------------------------------------------------------ settings defaults (NVS overrides)
constexpr uint16_t DEFAULT_ROTATION    = 0;     // 0 = native 1024x600 landscape; decided at bring-up
constexpr uint8_t DEFAULT_BRIGHTNESS   = 80;    // percent
constexpr bool DEFAULT_SHOW_STATUS     = true;

// The body camera's photo, shown in the card beside the body after each picture.
constexpr uint32_t CAMERA_PHOTO_S = 12;

}  // namespace config
