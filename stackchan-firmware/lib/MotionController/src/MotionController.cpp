#include "MotionController.h"

#include <cmath>

namespace {

// Self-test poses as offsets from neutral: centre, left, right, centre, up, centre.
// Deliberately small amplitudes; clamped to the configured soft limits.
constexpr HeadPose kSelfTestOffsets[] = {
    {0.0f, 0.0f}, {-20.0f, 0.0f}, {20.0f, 0.0f}, {0.0f, 0.0f}, {0.0f, 10.0f}, {0.0f, 0.0f},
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
    : _actuator(actuator), _cfg(config), _rate(config.head_update_hz)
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
    if (selfTestActive() || _suspended) {
        return false;
    }
    _owner_before_test = _owner;
    _owner             = MotionOwner::Calibration;
    _selftest_step     = 0;
    _selftest_step_at  = now_ms;
    submit(MotionOwner::Calibration,
           {_cfg.neutral.yaw_deg + kSelfTestOffsets[0].yaw_deg, _cfg.neutral.pitch_deg + kSelfTestOffsets[0].pitch_deg},
           _cfg.selftest_speed);
    return true;
}

void MotionController::advanceSelfTest(uint32_t now_ms)
{
    if (now_ms - _selftest_step_at < _cfg.selftest_step_ms) {
        return;
    }
    ++_selftest_step;
    _selftest_step_at = now_ms;
    if (_selftest_step >= kSelfTestSteps) {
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
    if (frames == nullptr || count == 0 || selfTestActive() || gestureActive() || _suspended) {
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

void MotionController::tick(uint32_t now_ms)
{
    if (_suspended) {
        return;
    }
    if (selfTestActive()) {
        advanceSelfTest(now_ms);
    }
    if (gestureActive()) {
        advanceGesture(now_ms);
    }
    if (!_has_target || !_rate.due(now_ms)) {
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
