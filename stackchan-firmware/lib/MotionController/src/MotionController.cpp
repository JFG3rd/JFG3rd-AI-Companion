#include "MotionController.h"

#include <cmath>

namespace {

// Self-test poses as offsets from neutral: centre, left, right, centre, up, centre. Also the homing at
// start (2026-12-07): the first step glides from wherever the limp head rests, so it gets twice the time.
// Moderate amplitudes; clamped to the configured soft limits.
constexpr HeadPose kSelfTestOffsets[] = {
    {0.0f, 0.0f}, {-20.0f, 0.0f}, {20.0f, 0.0f}, {0.0f, 0.0f}, {0.0f, 30.0f}, {0.0f, 0.0f},
};
constexpr int kSelfTestSteps = sizeof(kSelfTestOffsets) / sizeof(kSelfTestOffsets[0]);

float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

}  // namespace

const char* toString(MotionOwner o)
{
    switch (o) {
        case MotionOwner::AutoTrack:
            return "AUTO_TRACK";
        case MotionOwner::ManualGaze:
            return "MANUAL_GAZE";
        case MotionOwner::ManualHead:
            return "MANUAL_HEAD";
        case MotionOwner::Gesture:
            return "GESTURE";
        case MotionOwner::Calibration:
            return "CALIBRATION";
    }
    return "UNKNOWN";
}

MotionController::MotionController(IHeadActuator& actuator, const MotionConfig& config)
    : _actuator(actuator), _cfg(config), _rate(config.head_update_hz), _traj(config.trajectory)
{
}

HeadPose MotionController::clamp(const HeadPose& pose) const
{
    const HeadLimits& l = _owner == MotionOwner::Gesture ? _cfg.gesture_limits : _cfg.limits;
    HeadPose p;
    p.yaw_deg   = clampf(pose.yaw_deg, l.yaw_min_deg, l.yaw_max_deg);
    p.pitch_deg = clampf(pose.pitch_deg, l.pitch_min_deg, l.pitch_max_deg);
    return p;
}

void MotionController::setOwner(MotionOwner owner)
{
    _selftest_step = -1;
    if (_gesture) {
        // Cancelled by a command: go back to where the gesture started (inside
        // the everyday limits) before the new owner takes over.
        _gesture      = nullptr;
        _owner        = owner;
        _target       = clamp(_gesture_origin);
        _target_speed = 0.6f;
        _has_target   = true;
        return;
    }
    if (owner != _owner) {
        _has_target = false;  // never apply a stale target from the previous owner
        if (_cfg.smooth && _traj.started()) _target = _traj.pose();  // smooth: brake to a stop where it is
    }
    _owner = owner;
}

bool MotionController::submit(MotionOwner source, const HeadPose& pose, float speed)
{
    if (source != _owner) {
        return false;
    }
    _target       = clamp(pose);
    _target_speed = clampf(speed, 0.0f, 1.0f);
    _has_target   = true;
    return true;
}

bool MotionController::startSelfTest(uint32_t now_ms)
{
    if (selfTestActive() || _suspended || _held) {
        return false;
    }
    _owner_before_test = _owner;
    _owner             = MotionOwner::Calibration;
    _selftest_step     = 0;
    _selftest_step_at  = now_ms;
    _selftest_miss     = -1.0f;
    submit(MotionOwner::Calibration,
           {_cfg.neutral.yaw_deg + kSelfTestOffsets[0].yaw_deg, _cfg.neutral.pitch_deg + kSelfTestOffsets[0].pitch_deg},
           _cfg.selftest_speed);
    return true;
}

void MotionController::advanceSelfTest(uint32_t now_ms)
{
    const uint32_t step_ms = _selftest_step == 0 ? 2 * _cfg.selftest_step_ms : _cfg.selftest_step_ms;
    if (now_ms - _selftest_step_at < step_ms) {
        return;
    }
    // Did the servos get there? (A blocking bus read, once per step.)
    HeadPose real;
    if (_actuator.readPose(real)) {
        const HeadPose& off = kSelfTestOffsets[_selftest_step];
        const HeadPose want = clamp({_cfg.neutral.yaw_deg + off.yaw_deg, _cfg.neutral.pitch_deg + off.pitch_deg});
        const float miss    = std::fmax(std::fabs(real.yaw_deg - want.yaw_deg), std::fabs(real.pitch_deg - want.pitch_deg));
        _selftest_miss      = std::fmax(_selftest_miss, miss);
    }
    ++_selftest_step;
    _selftest_step_at = now_ms;
    if (_selftest_step >= kSelfTestSteps) {
        ++_selftest_runs;
        _selftest_step = -1;
        _owner         = _owner_before_test;
        _has_target    = false;  // hold at neutral; the restored owner submits when it wants to move
        return;
    }
    const HeadPose& off = kSelfTestOffsets[_selftest_step];
    submit(MotionOwner::Calibration, {_cfg.neutral.yaw_deg + off.yaw_deg, _cfg.neutral.pitch_deg + off.pitch_deg},
           _cfg.selftest_speed);
}

bool MotionController::startGesture(const Keyframe* frames, size_t count, uint32_t now_ms)
{
    if (frames == nullptr || count == 0 || selfTestActive() || gestureActive() || _suspended || _held) {
        return false;
    }
    _gesture_origin       = _has_written ? _last_written : _cfg.neutral;
    _owner_before_gesture = _owner;
    _owner                = MotionOwner::Gesture;
    _gesture              = frames;
    _gesture_count        = count;
    _gesture_step         = 0;
    _gesture_step_at      = now_ms;
    submitGestureStep();
    return true;
}

bool MotionController::replaceGesture(const Keyframe* frames, size_t count, uint32_t now_ms)
{
    if (!gestureActive()) {
        return startGesture(frames, count, now_ms);
    }
    if (frames == nullptr || count == 0 || selfTestActive() || _suspended) {
        return false;
    }
    _gesture         = frames;  // origin and the owner to return to stay those of the first gesture
    _gesture_count   = count;
    _gesture_step    = 0;
    _gesture_step_at = now_ms;
    submitGestureStep();
    return true;
}

const Keyframe* MotionController::gestureFrame() const
{
    return (_gesture && _gesture_step < _gesture_count) ? &_gesture[_gesture_step] : nullptr;
}

void MotionController::submitGestureStep()
{
    if (_gesture_step < _gesture_count) {
        const Keyframe& k = _gesture[_gesture_step];
        submit(MotionOwner::Gesture,
               {_gesture_origin.yaw_deg + k.offset.yaw_deg, _gesture_origin.pitch_deg + k.offset.pitch_deg}, k.speed);
    } else {
        submit(MotionOwner::Gesture, _gesture_origin, 0.6f);  // back to the start pose
    }
}

void MotionController::advanceGesture(uint32_t now_ms)
{
    // The return step holds long enough for the head to arrive.
    const uint32_t hold = _gesture_step < _gesture_count ? _gesture[_gesture_step].hold_ms : 600;
    if (now_ms - _gesture_step_at < hold) {
        return;
    }
    _gesture_step_at = now_ms;
    if (_gesture_step >= _gesture_count) {
        _gesture    = nullptr;
        _owner      = _owner_before_gesture;
        _has_target = false;  // hold at the origin; the restored owner submits when it wants to move
        return;
    }
    ++_gesture_step;
    submitGestureStep();
}

void MotionController::setHeld(bool held)
{
    if (held == _held) return;
    _held = held;
    if (held) {
        if (selfTestActive()) {
            _selftest_step = -1;
            _owner         = _owner_before_test;
        }
        if (gestureActive()) {
            _gesture = nullptr;
            _owner   = _owner_before_gesture;
        }
        _has_target = false;
    } else if (_cfg.smooth && _has_written) {
        _traj.reset(_last_written);  // on from where it stopped, at rest (not the old path's speed)
    }
}

void MotionController::tick(uint32_t now_ms)
{
    if (_suspended || _held) {
        return;
    }
    if (selfTestActive()) {
        advanceSelfTest(now_ms);
    }
    if (gestureActive()) {
        advanceGesture(now_ms);
    }
    // Smooth moves finish their path (to the last target: the gesture's origin, neutral after the self-test,
    // or a stop after an owner change) even when no target is pending.
    if ((!_has_target && !(_cfg.smooth && _traj.moving())) || !_rate.due(now_ms)) {
        return;
    }
    if (_cfg.smooth) {
        tickSmooth(now_ms);
        return;
    }
    if (_has_written && std::fabs(_target.yaw_deg - _last_written.yaw_deg) <= _cfg.deadzone_deg &&
        std::fabs(_target.pitch_deg - _last_written.pitch_deg) <= _cfg.deadzone_deg) {
        return;
    }
    _actuator.moveTo(_target, _target_speed);
    _last_written = _target;
    _has_written  = true;
}

// Smooth moves: an eased path towards the target, a pose for the servos each tick (HeadTrajectory).
void MotionController::tickSmooth(uint32_t now_ms)
{
    const float dt = _ticked ? static_cast<float>(now_ms - _last_tick_ms) / 1000.0f : 0.0f;
    _last_tick_ms  = now_ms;
    _ticked        = true;
    const bool limp = !_actuator.torqueEnabled();
    if (!limp) _limp_synced = false;
    if ((limp && !_limp_synced) || !_traj.started()) {
        // The head was limp (or this is the first move): start the path where the servos really are, once.
        _limp_synced = limp;
        HeadPose real;
        if (_actuator.readPose(real)) {
            _traj.reset(clamp(real));
        } else if (_has_written) {
            _traj.reset(_last_written);
        } else if (!_traj.started()) {
            _traj.reset(_target);  // nothing known: the first pose is the target itself
        }
    }
    if (!_traj.moving() && _has_written && std::fabs(_target.yaw_deg - _traj.pose().yaw_deg) <= _cfg.deadzone_deg &&
        std::fabs(_target.pitch_deg - _traj.pose().pitch_deg) <= _cfg.deadzone_deg) {
        return;  // at rest, and the new target is within the dead zone: no tiny moves
    }
    const HeadPose& p = _traj.step(_target, _target_speed, dt);
    if (_has_written && std::fabs(p.yaw_deg - _last_written.yaw_deg) < 0.05f &&
        std::fabs(p.pitch_deg - _last_written.pitch_deg) < 0.05f) {
        return;  // below the servos' resolution
    }
    // The path is already smooth: the BSP's spring follows it closely (speed 1.0: its stiffest spring).
    _actuator.moveTo(p, 1.0f);
    _last_written = p;
    _has_written  = true;
}
