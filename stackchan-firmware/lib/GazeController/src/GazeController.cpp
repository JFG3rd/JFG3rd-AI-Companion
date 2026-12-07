#include "GazeController.h"

#include <cmath>

namespace {
float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}
float clampUnit(float v)
{
    return clampf(v, -1.0f, 1.0f);
}
float approach(float from, float to, float max_step)
{
    const float d = to - from;
    if (d > max_step) return from + max_step;
    if (d < -max_step) return from - max_step;
    return to;
}
constexpr float kRadToDeg = 57.29578f;
}  // namespace

GazeController::GazeController(const GazeConfig& config) : _cfg(config)
{
    _desired = _commanded = _est = _cfg.neutral;
}

void GazeController::setTarget(const GazeTarget& t)
{
    _target.x = clampUnit(t.x);
    _target.y = clampUnit(t.y);
    _desired  = headPoseFor(_target);
}

void GazeController::setDirection(float yaw_deg, float pitch_deg)
{
    _desired = {yaw_deg, pitch_deg};
}

HeadPose GazeController::directionTo(float x_mm, float y_mm, float face_rise_mm)
{
    HeadPose p;
    const float dist = std::hypot(x_mm, y_mm);
    if (dist < 1.0f) return p;  // on top of the robot: straight ahead
    p.yaw_deg   = std::atan2(x_mm, y_mm) * kRadToDeg;
    p.pitch_deg = std::atan2(face_rise_mm, dist) * kRadToDeg;
    return p;
}

HeadPose GazeController::headPoseFor(const GazeTarget& t) const
{
    HeadPose p;
    p.yaw_deg   = _cfg.neutral.yaw_deg + clampUnit(t.x) * _cfg.field_yaw_deg;
    // Up and down may differ: the head tilts up to 90, but not below level (the eyes look down for it).
    const float y    = clampUnit(t.y);
    const float down = _cfg.field_pitch_down_deg >= 0.0f ? _cfg.field_pitch_down_deg : _cfg.field_pitch_deg;
    p.pitch_deg      = _cfg.neutral.pitch_deg + y * (y >= 0.0f ? _cfg.field_pitch_deg : down);
    return p;
}

void GazeController::syncHead(const HeadPose& pose)
{
    _commanded = _est = pose;
    _pending   = false;
}

const GazeOutput& GazeController::update(uint32_t now_ms)
{
    const float dt = _started ? clampf(static_cast<float>(now_ms - _last_ms) / 1000.0f, 0.0f, 0.2f) : 0.0f;
    _last_ms       = now_ms;
    _started       = true;

    // Where the head should end up: the direction, inside its limits.
    const HeadPose goal = {clampf(_desired.yaw_deg, _cfg.limits.yaw_min_deg, _cfg.limits.yaw_max_deg),
                           clampf(_desired.pitch_deg, _cfg.limits.pitch_min_deg, _cfg.limits.pitch_max_deg)};
    const float err_yaw   = std::fabs(goal.yaw_deg - _commanded.yaw_deg);
    const float err_pitch = std::fabs(goal.pitch_deg - _commanded.pitch_deg);
    const float err       = std::fmax(err_yaw, err_pitch);
    const float dz_pitch  = _cfg.deadzone_pitch_deg >= 0.0f ? _cfg.deadzone_pitch_deg : _cfg.deadzone_deg;

    _out.move = false;
    if (err_yaw > _cfg.deadzone_deg || err_pitch > dz_pitch) {
        if (!_pending) {
            _pending       = true;
            _pending_since = now_ms;
        }
        if (now_ms - _pending_since >= _cfg.head_lag_ms) {
            // Bigger turns go faster; small ones stay gentle.
            const float k = clampf(err / _cfg.speed_full_error_deg, 0.0f, 1.0f);
            _speed        = _cfg.speed_min + k * (_cfg.speed_max - _cfg.speed_min);
            _commanded    = goal;
            _out.move     = true;
            _out.pose     = goal;
            _out.speed    = _speed;
            // Stay "pending" while the target keeps moving: no new lag for each step of a walk.
        }
    } else {
        _pending = false;
    }

    // Where the head probably is by now.
    const float step = _cfg.head_rate_deg_s * _speed * dt;
    _est.yaw_deg     = approach(_est.yaw_deg, _commanded.yaw_deg, step);
    _est.pitch_deg   = approach(_est.pitch_deg, _commanded.pitch_deg, step);
    if (_have_actual) {  // the motion controller's path is better than the estimate
        _est         = _actual;
        _have_actual = false;
    }

    // The eyes cover what the head has not (or cannot) cover.
    _out.eye_x = clampUnit((_desired.yaw_deg - _est.yaw_deg) / _cfg.eye_range_yaw_deg);
    _out.eye_y = clampUnit((_desired.pitch_deg - _est.pitch_deg) / _cfg.eye_range_pitch_deg);
    return _out;
}
