#include "StackChanHeadActuator.h"

#include <M5StackChan.h>

#include <cmath>

#include "Config.h"

void StackChanHeadActuator::setTorque(bool enabled)
{
    M5StackChan.Motion.setTorqueEnabled(enabled);
    _torque = enabled;
    if (!enabled) {
        _resync = true;  // the head may be moved by hand while limp
    }
}

void StackChanHeadActuator::moveTo(const HeadPose& pose, float speed)
{
    if (!_torque) {
        setTorque(true);
    }
    // Project convention -> BSP units (0.1 deg) and sign.
    const int yaw   = static_cast<int>(std::lround(pose.yaw_deg * 10.0f * config::HEAD_YAW_BSP_SIGN));
    const int pitch = static_cast<int>(std::lround(pose.pitch_deg * 10.0f * config::HEAD_PITCH_BSP_SIGN));
    const int spd   = static_cast<int>(std::lround(speed * 1000.0f));

    if (_resync) {
        // With auto angle sync the BSP starts the animation from the measured
        // servo angle (one blocking bus read) instead of a stale internal value.
        // Only needed once after the head was limp.
        M5StackChan.Motion.setAutoAngleSyncEnabled(true);
        M5StackChan.Motion.move(yaw, pitch, spd);
        M5StackChan.Motion.setAutoAngleSyncEnabled(false);
        _resync = false;
        return;
    }
    M5StackChan.Motion.move(yaw, pitch, spd);
}

bool StackChanHeadActuator::readPose(HeadPose& out)
{
    // The real servo angles (BSP units 0.1 deg, its signs), e.g. to start a smooth move where a limp head was left.
    // getCurrentAngles reads each servo over the bus (falling back to the commanded angle on a failed read).
    const auto a  = M5StackChan.Motion.getCurrentAngles();
    out.yaw_deg   = a.x / 10.0f * config::HEAD_YAW_BSP_SIGN;
    out.pitch_deg = a.y / 10.0f * config::HEAD_PITCH_BSP_SIGN;
    return true;
}
