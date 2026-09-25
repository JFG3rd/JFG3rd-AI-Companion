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

// ------------------------------------------------------------------ loop rates (Hz)
constexpr float RENDER_RATE_HZ      = 30.0f;  // body animation; bring-up target >= 30 fps
constexpr float STATUS_RATE_HZ      = 4.0f;   // status bar text
constexpr float NET_POLL_RATE_HZ    = 10.0f;  // Wi-Fi link state -> LEDs, Pi link
constexpr float BODY_STATE_RATE_HZ  = 1.0f;   // body_state telemetry
constexpr float WEB_SNAPSHOT_RATE_HZ = 4.0f;  // copy for /api/status
constexpr float TOUCH_MAX_RATE_HZ   = 5.0f;   // protocol limit for `touch`
constexpr int MAX_INBOUND_PER_TICK  = 8;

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

}  // namespace config
