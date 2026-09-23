// GazeController: turns an attention/gaze target into physical motion.
//
// A gaze target is a *direction of attention*, never a servo angle:
//   x: -1.0 = robot's far left .. +1.0 = far right  (maps to +/- field_yaw_deg)
//   y: -1.0 = down            .. +1.0 = up          (maps to +/- field_pitch_deg)
// relative to the neutral forward direction.
//
// Milestone 1 placeholder: the whole gaze offset is given to the head.
// Milestone 2 replaces headPoseFor() with the eyes-first / head-follows /
// eyes-recentre model; callers do not change.
#pragma once

#include "MotionTypes.h"

struct GazeTarget {
    float x = 0.0f;
    float y = 0.0f;
};

struct GazeConfig {
    float field_yaw_deg   = 60.0f;
    float field_pitch_deg = 20.0f;
    HeadPose neutral;
};

class GazeController {
public:
    explicit GazeController(const GazeConfig& config) : _cfg(config) {}

    void setTarget(const GazeTarget& t);
    const GazeTarget& target() const { return _target; }

    HeadPose headPoseFor(const GazeTarget& t) const;

private:
    GazeConfig _cfg;
    GazeTarget _target;
};
