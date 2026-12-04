// MotionController: the single authoritative path to the head servos.
//
// Every head movement request carries the MotionOwner it comes from. Only the
// current owner's requests are accepted, so two subsystems can never fight over
// the servos. Writes to the actuator are rate limited (HEAD_UPDATE_HZ) and
// suppressed inside a dead zone, independent of how often sources submit.
#pragma once

#include <cstddef>
#include <cstdint>

#include "MotionTypes.h"
#include "RateLimiter.h"

struct MotionConfig {
    HeadLimits limits;
    // Wider limits, only while a gesture owns the head (e.g. a tantrum looking
    // at the ceiling). Everyday gaze and commands keep `limits`.
    HeadLimits gesture_limits;
    HeadPose neutral;
    float deadzone_deg         = 0.5f;
    float head_update_hz       = 25.0f;
    float selftest_speed       = 0.3f;
    uint32_t selftest_step_ms  = 1500;
};

class MotionController {
public:
    MotionController(IHeadActuator& actuator, const MotionConfig& config);

    MotionOwner owner() const { return _owner; }
    // Hand base-pose ownership to another subsystem. Cancels a running self-test
    // and drops any pending target of the previous owner (the head holds).
    void setOwner(MotionOwner owner);

    // Request a base pose. Returns false (and ignores it) if `source` is not the owner.
    bool submit(MotionOwner source, const HeadPose& pose, float speed);

    // Non-blocking servo self-test, stepped from tick(). Runs as Calibration owner
    // and restores the previous owner when done.
    bool startSelfTest(uint32_t now_ms);
    bool selfTestActive() const { return _selftest_step >= 0; }

    // Play a keyframe gesture as the Gesture owner. The frames must outlive it
    // (static tables). Refused while a self-test or another gesture runs, or
    // while suspended. Afterwards the head returns to where it started and the
    // previous owner gets the head back. setOwner() (a new command) cancels it,
    // returning to the start pose first so the head is never left stranded.
    bool startGesture(const Keyframe* frames, size_t count, uint32_t now_ms);
    // Like startGesture, but a running gesture is replaced instead of refusing: the new one starts
    // from the same origin (where the first one began) and returns there. `frames` may be the
    // running gesture's own buffer (it is read from step 0 again).
    bool replaceGesture(const Keyframe* frames, size_t count, uint32_t now_ms);
    bool gestureActive() const { return _gesture != nullptr; }
    // The step being played, or nullptr (also nullptr while returning).
    const Keyframe* gestureFrame() const;

    // While suspended (e.g. OTA in progress) nothing is written to the servos.
    void setSuspended(bool suspended) { _suspended = suspended; }
    bool suspended() const { return _suspended; }

    void tick(uint32_t now_ms);

    HeadPose commanded() const { return _last_written; }
    bool hasCommanded() const { return _has_written; }
    bool torqueEnabled() const { return _actuator.torqueEnabled(); }

    HeadPose clamp(const HeadPose& pose) const;

private:
    void advanceSelfTest(uint32_t now_ms);
    void advanceGesture(uint32_t now_ms);
    void submitGestureStep();

    IHeadActuator& _actuator;
    MotionConfig _cfg;
    RateLimiter _rate;

    MotionOwner _owner         = MotionOwner::AutoTrack;
    MotionOwner _owner_before_test = MotionOwner::AutoTrack;
    bool _suspended            = false;

    bool _has_target           = false;
    HeadPose _target;
    float _target_speed        = 0.5f;

    bool _has_written          = false;
    HeadPose _last_written;

    int _selftest_step         = -1;
    uint32_t _selftest_step_at = 0;

    const Keyframe* _gesture   = nullptr;
    size_t _gesture_count      = 0;
    size_t _gesture_step       = 0;   // == _gesture_count while returning to the origin
    uint32_t _gesture_step_at  = 0;
    HeadPose _gesture_origin;
    MotionOwner _owner_before_gesture = MotionOwner::AutoTrack;
};
