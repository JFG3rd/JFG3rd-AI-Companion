#include "HardwareInit.h"

#include <M5StackChan.h>
#include <esp_log.h>

#include "Config.h"

static const char* TAG = "HardwareInit";

namespace hw {

void begin()
{
    // StackChan-BSP (pinned 8d4d6fc) begin():
    //   M5.begin() with the default M5Unified config  -> output_power = true, so
    //       M5Unified requests the CoreS3 5 V port output (PORT.A/B/C) itself.
    //       On CoreS3/StackChan M5Unified only switches the boost on when the bus
    //       is not already externally powered (avoids back-feeding USB/body power).
    //       We therefore do NOT call M5.Power.setExtOutput() again here.
    //   PY32 IO expander: servo power (VM EN) on, RGB LEDs off.
    //   Servo bus: SCSCL on UART1, 1 Mbaud, TX G6 / RX G7; servo IDs 1 (yaw), 2 (pitch).
    //       Servo::init() reads the current position and leaves torque OFF, so the
    //       head does not move at boot.
    //   Motion task: FreeRTOS "motion_task", prio 10, 20 ms period, spring animation.
    M5StackChan.begin();

    M5.Display.setBrightness(config::DISPLAY_BRIGHTNESS);
    M5.Display.setRotation(1);

    // Single authoritative motion path: only our MotionController commands the head.
    // The BSP default would drop torque whenever a servo is at rest (auto torque
    // release) and re-read the physical angle before every new target (auto
    // angle sync = blocking bus read each time). Both are disabled; the
    // actuator controls torque explicitly.
    M5StackChan.Motion.setAutoTorqueReleaseEnabled(false);
    M5StackChan.Motion.setAutoAngleSyncEnabled(false);

    ESP_LOGI(TAG, "board=%d ext5V(port)=%s battery=%.2fV", static_cast<int>(M5.getBoard()),
             M5.Power.getExtOutput() ? "on" : "off/external", M5StackChan.getBatteryVoltage());
}

}  // namespace hw
