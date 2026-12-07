#pragma once

#include "MotionTypes.h"

// IHeadActuator backed by StackChan-BSP Motion (SCS0009 serial servos).
// The only code in the firmware that calls M5StackChan.Motion.
class StackChanHeadActuator : public IHeadActuator {
public:
    void moveTo(const HeadPose& pose, float speed) override;
    void setTorque(bool enabled) override;
    bool torqueEnabled() const override { return _torque; }
    bool readPose(HeadPose& out) override;  // the servos' measured angles (a blocking bus read)

private:
    bool _torque = false;  // BSP leaves torque off after init
    bool _resync = true;   // re-read the physical angle before the first move after limp
};
