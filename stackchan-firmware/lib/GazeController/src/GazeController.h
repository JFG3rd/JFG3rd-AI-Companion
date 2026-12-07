// GazeController: turns a direction of attention into eye and head motion.
//
// A gaze target is a *direction*, never a servo angle. Two ways to give it:
//   setTarget({x, y})          the `look` command: x -1 = the robot's far left ..
//                              +1 = far right (+/- field_yaw_deg), y -1 = down ..
//                              +1 = up (+/- field_pitch_deg), from neutral;
//   setDirection(yaw, pitch)   degrees, e.g. from directionTo() a tracked person.
//
// The natural model (Milestone 2): the eyes go to the target at once; the head
// starts after head_lag_ms, turns there, and the eyes recentre as it arrives.
// Small changes inside deadzone_deg move only the eyes. update() returns the
// eye offset for the face and, when the head should move, the pose to submit.
//
// The head's real position is not read back; it is estimated from the commands
// (it approaches the commanded pose at head_rate_deg_s * speed).
#pragma once

#include <cstdint>

#include "MotionTypes.h"

struct GazeTarget {
    float x = 0.0f;
    float y = 0.0f;
};

struct GazeConfig {
    float field_yaw_deg   = 60.0f;
    float field_pitch_deg = 20.0f;      // y = +1 (up)
    float field_pitch_down_deg = -1.0f; // y = -1 (down); < 0: field_pitch_deg
    HeadPose neutral;
    HeadLimits limits;                 // where the head may go (the eyes cover the rest)
    float eye_range_yaw_deg   = 25.0f; // eye offset +/-1 = this many degrees
    float eye_range_pitch_deg = 15.0f;
    uint32_t head_lag_ms      = 150;   // the head starts this long after the eyes
    float deadzone_deg        = 3.0f;  // smaller changes move only the eyes (yaw)
    float deadzone_pitch_deg  = -1.0f; // the same for pitch; < 0: deadzone_deg
    float speed_min           = 0.15f; // head speed for a small turn ...
    float speed_max           = 0.6f;  // ... and for one of speed_full_error_deg or more
    float speed_full_error_deg = 40.0f;
    float head_rate_deg_s     = 150.0f; // estimated head speed at speed 1.0
};

struct GazeOutput {
    float eye_x = 0.0f;  // -1 .. 1, same convention as GazeTarget
    float eye_y = 0.0f;
    bool move   = false; // submit `pose` at `speed` now
    HeadPose pose;
    float speed = 0.0f;
};

class GazeController {
public:
    explicit GazeController(const GazeConfig& config);

    void setTarget(const GazeTarget& t);
    const GazeTarget& target() const { return _target; }
    void setDirection(float yaw_deg, float pitch_deg);
    HeadPose direction() const { return _desired; }

    // Direction to a point in body coordinates (mm; +x right, +y ahead, origin
    // under the head's yaw axis). face_rise_mm: how far above the robot's eyes
    // the person's face is (negative = below).
    static HeadPose directionTo(float x_mm, float y_mm, float face_rise_mm);

    // The M1 mapping, still used for the limits of `look`.
    HeadPose headPoseFor(const GazeTarget& t) const;

    // Call at the gaze rate. `dt` comes from successive now_ms values.
    const GazeOutput& update(uint32_t now_ms);

    // The head is (about) here now: after another owner moved it, or at start.
    void syncHead(const HeadPose& pose);
    // Where the head really is on its way (the motion controller's smooth path), each update: the eyes then
    // cover exactly what the head has not, instead of an estimate.
    void trackHead(const HeadPose& actual) { _actual = actual; _have_actual = true; }
    HeadPose headEstimate() const { return _est; }

private:
    GazeConfig _cfg;
    GazeTarget _target;
    HeadPose _desired;       // where to look
    HeadPose _commanded;     // last pose given to the head
    HeadPose _est;           // where the head probably is
    HeadPose _actual;        // where the head is (trackHead), if given
    bool _have_actual = false;
    float _speed       = 0.3f;
    uint32_t _pending_since = 0;
    bool _pending      = false;
    uint32_t _last_ms  = 0;
    bool _started      = false;
    GazeOutput _out;
};
