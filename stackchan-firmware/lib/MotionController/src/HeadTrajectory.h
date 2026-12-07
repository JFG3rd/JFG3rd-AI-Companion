// HeadTrajectory: smooth head moves (2026-12-06, user: "when the head moves it jerks at every movement").
//
// The BSP moves each servo with a critically damped spring. Such a spring starts with its highest acceleration
// at the very first instant, so every new goal began with a jolt (and the gaze gives a new goal every few
// degrees while it follows someone). Here the motion controller plans the path itself, per axis, with limited
// speed, acceleration and jerk: moves ease in and ease out (an S-curve), a new goal mid-move bends the path
// without a jolt, and it brakes in time so it does not overshoot. The pose is sent to the servos at the
// motion rate; the BSP's spring then only follows a path that is already smooth.
// Pure C++: native tests in test/test_motion.
#pragma once

#include "MotionTypes.h"

struct TrajectoryConfig {
    float rate_deg_s   = 150.0f;  // top speed at speed 1.0 (a gaze speed of 0.3 -> 45 deg/s)
    float accel_deg_s2 = 400.0f;  // most acceleration (and braking)
    float jerk_deg_s3  = 3000.0f; // how fast the acceleration may change: the "ease"
};

class HeadTrajectory {
public:
    explicit HeadTrajectory(const TrajectoryConfig& cfg = TrajectoryConfig{}) : _cfg(cfg) {}

    void reset(const HeadPose& pose);  // here, at rest
    bool started() const { return _started; }
    // One step towards `goal` with top speed speed * rate_deg_s; returns the new pose.
    const HeadPose& step(const HeadPose& goal, float speed, float dt_s);
    const HeadPose& pose() const { return _pose; }
    bool moving() const { return _yaw.moving() || _pitch.moving(); }

private:
    struct Axis {
        float p = 0.0f, v = 0.0f, a = 0.0f;
        bool moving() const { return v != 0.0f || a != 0.0f; }
        void step(float goal, float vmax, const TrajectoryConfig& cfg, float dt);
    };
    TrajectoryConfig _cfg;
    Axis _yaw, _pitch;
    HeadPose _pose;
    bool _started = false;
};
