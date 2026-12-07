#include "HeadTrajectory.h"

#include <algorithm>
#include <cmath>

namespace {
float clampAbs(float v, float lim) { return std::max(-lim, std::min(lim, v)); }
constexpr float kVelTau   = 0.06f;  // how quickly the speed follows what is wanted (s)
constexpr float kBrake    = 0.8f;   // brake with this share of the most acceleration (room for the jerk limit)
constexpr float kSettleDeg = 0.05f;
constexpr float kSettleVel = 1.0f;  // deg/s
}  // namespace

void HeadTrajectory::Axis::step(float goal, float vmax, const TrajectoryConfig& cfg, float dt)
{
    const float e = goal - p;
    if (std::fabs(e) < kSettleDeg && std::fabs(v) < kSettleVel) {
        p = goal;
        v = a = 0.0f;
        return;
    }
    // The speed wanted now: towards the goal, at most vmax, and no more than lets it brake to a stop in time.
    // Braking needs t_j = a / jerk to build up, during which it still travels about v * t_j:
    // v^2 / (2 ab) + v t_j = |e|  ->  v = ab (sqrt(t_j^2 + 2 |e| / ab) - t_j).
    const float ab     = cfg.accel_deg_s2 * kBrake;
    const float tj     = cfg.accel_deg_s2 / cfg.jerk_deg_s3;
    const float stop_v = ab * (std::sqrt(tj * tj + 2.0f * std::fabs(e) / ab) - tj);
    const float v_want = std::copysign(std::min(vmax, stop_v), e);
    // (While the acceleration ramps down the speed passes vmax by a few percent: harmless.)
    const float a_want = clampAbs((v_want - v) / std::max(dt, kVelTau), cfg.accel_deg_s2);
    a += clampAbs(a_want - a, cfg.jerk_deg_s3 * dt);  // the acceleration ramps: no jolt
    v += a * dt;
    const float before = e;
    p += v * dt;
    if ((goal - p) * before < 0.0f && std::fabs(v) < 20.0f) {  // just past the goal at walking pace: stop there
        p = goal;
        v = a = 0.0f;
    }
}

void HeadTrajectory::reset(const HeadPose& pose)
{
    _yaw   = Axis{pose.yaw_deg, 0.0f, 0.0f};
    _pitch = Axis{pose.pitch_deg, 0.0f, 0.0f};
    _pose  = pose;
    _started = true;
}

const HeadPose& HeadTrajectory::step(const HeadPose& goal, float speed, float dt_s)
{
    if (!_started) reset(goal);
    const float dt   = std::max(0.0f, std::min(dt_s, 0.1f));
    const float vmax = std::max(0.05f, std::min(speed, 1.0f)) * _cfg.rate_deg_s;
    _yaw.step(goal.yaw_deg, vmax, _cfg, dt);
    _pitch.step(goal.pitch_deg, vmax, _cfg, dt);
    _pose = {_yaw.p, _pitch.p};
    return _pose;
}
