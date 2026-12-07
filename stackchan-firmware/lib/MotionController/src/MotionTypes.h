#pragma once

#include <cstdint>

// Project-wide head pose convention (robot frame, as seen from behind the robot):
//   yaw_deg   > 0  = head turns to the robot's right
//   pitch_deg > 0  = head tilts up
// Conversion to the StackChan-BSP units/sign happens only in the actuator.
struct HeadPose {
    float yaw_deg   = 0.0f;
    float pitch_deg = 0.0f;
};

struct HeadLimits {
    float yaw_min_deg   = -60.0f;
    float yaw_max_deg   = 60.0f;
    float pitch_min_deg = 0.0f;
    float pitch_max_deg = 30.0f;
};

// One step of a gesture, relative to the pose the gesture started at. The head
// moves there at `speed` and stays for `hold_ms` before the next step.
// `eyes_y` is where the face's eyes look during the step (-1..1, 0 = centre).
struct Keyframe {
    HeadPose offset;
    float speed      = 0.8f;
    uint32_t hold_ms = 200;
    float eyes_y     = 0.0f;
    float eyes_x     = 0.0f;  // -1..1, the same sign as yaw (e.g. the eyes lead a look aside)
};

// Which subsystem owns the *base* head pose. Exactly one at a time.
enum class MotionOwner : uint8_t {
    AutoTrack,    // radar-driven attention (M2); in M1 it holds the current pose
    ManualGaze,   // Pi `look` command routed through GazeController
    ManualHead,   // Pi `head` command: explicit pose for diagnostics/calibration
    Gesture,      // an expressive keyframe gesture (e.g. tantrum); returns to the start pose
    Calibration,  // servo self-test / calibration routines
};

const char* toString(MotionOwner o);

// Hardware seam: the only thing that talks to the servos.
class IHeadActuator {
public:
    virtual ~IHeadActuator() = default;
    // speed: 0..1
    virtual void moveTo(const HeadPose& pose, float speed) = 0;
    virtual void setTorque(bool enabled)                   = 0;
    virtual bool torqueEnabled() const                     = 0;
    // Where the servos really are (a bus read), e.g. after the head was limp; false if not known.
    virtual bool readPose(HeadPose& out) { (void)out; return false; }
};
