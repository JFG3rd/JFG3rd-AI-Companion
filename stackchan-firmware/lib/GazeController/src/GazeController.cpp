#include "GazeController.h"

namespace {
float clampUnit(float v)
{
    return v < -1.0f ? -1.0f : (v > 1.0f ? 1.0f : v);
}
}  // namespace

void GazeController::setTarget(const GazeTarget& t)
{
    _target.x = clampUnit(t.x);
    _target.y = clampUnit(t.y);
}

HeadPose GazeController::headPoseFor(const GazeTarget& t) const
{
    HeadPose p;
    p.yaw_deg   = _cfg.neutral.yaw_deg + clampUnit(t.x) * _cfg.field_yaw_deg;
    p.pitch_deg = _cfg.neutral.pitch_deg + clampUnit(t.y) * _cfg.field_pitch_deg;
    return p;
}
