// Host tests for motion ownership, gaze mapping and rate limiting.
//   pio test -e native -f test_motion
#include <unity.h>

#include <algorithm>
#include <cmath>

#include "GazeController.h"
#include "HeadTrajectory.h"
#include "Gestures.h"
#include "SpeechBehaviour.h"
#include "MotionController.h"
#include "RateLimiter.h"

namespace {

class FakeActuator : public IHeadActuator {
public:
    void moveTo(const HeadPose& pose, float speed) override
    {
        last = pose;
        last_speed = speed;
        ++moves;
    }
    void setTorque(bool enabled) override { torque = enabled; }
    bool torqueEnabled() const override { return torque; }

    HeadPose last;
    float last_speed = 0.0f;
    int moves        = 0;
    bool torque      = false;
};

MotionConfig testConfig()
{
    MotionConfig c;
    c.limits           = {-60.0f, 60.0f, 0.0f, 30.0f};
    c.neutral          = {0.0f, 5.0f};
    c.deadzone_deg     = 0.5f;
    c.head_update_hz   = 20.0f;  // 50 ms
    c.selftest_step_ms = 1000;
    c.gesture_limits   = {-60.0f, 60.0f, 0.0f, 45.0f};
    return c;
}

}  // namespace

void setUp() {}
void tearDown() {}

void test_default_owner_is_auto_track_and_idle()
{
    FakeActuator a;
    MotionController m(a, testConfig());
    TEST_ASSERT_EQUAL(MotionOwner::AutoTrack, m.owner());
    m.tick(0);
    m.tick(1000);
    TEST_ASSERT_EQUAL_INT(0, a.moves);  // boot: no movement without a command
}

void test_only_owner_may_submit()
{
    FakeActuator a;
    MotionController m(a, testConfig());
    m.setOwner(MotionOwner::ManualHead);
    TEST_ASSERT_FALSE(m.submit(MotionOwner::ManualGaze, {10, 5}, 0.5f));
    TEST_ASSERT_FALSE(m.submit(MotionOwner::AutoTrack, {10, 5}, 0.5f));
    TEST_ASSERT_TRUE(m.submit(MotionOwner::ManualHead, {15, 8}, 0.5f));
    m.tick(0);
    TEST_ASSERT_EQUAL_INT(1, a.moves);
    TEST_ASSERT_EQUAL_FLOAT(15.0f, a.last.yaw_deg);
}

void test_owner_change_drops_stale_target()
{
    FakeActuator a;
    MotionController m(a, testConfig());
    m.setOwner(MotionOwner::ManualHead);
    m.submit(MotionOwner::ManualHead, {15, 8}, 0.5f);
    m.setOwner(MotionOwner::AutoTrack);
    m.tick(0);
    TEST_ASSERT_EQUAL_INT(0, a.moves);
}

void test_clamps_to_soft_limits()
{
    FakeActuator a;
    MotionController m(a, testConfig());
    m.setOwner(MotionOwner::ManualHead);
    m.submit(MotionOwner::ManualHead, {120, -40}, 2.0f);
    m.tick(0);
    TEST_ASSERT_EQUAL_FLOAT(60.0f, a.last.yaw_deg);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, a.last.pitch_deg);
    TEST_ASSERT_EQUAL_FLOAT(1.0f, a.last_speed);
}

void test_rate_limit_and_deadzone()
{
    FakeActuator a;
    MotionController m(a, testConfig());
    m.setOwner(MotionOwner::ManualHead);
    m.submit(MotionOwner::ManualHead, {10, 5}, 0.5f);
    m.tick(0);
    m.submit(MotionOwner::ManualHead, {20, 5}, 0.5f);
    m.tick(10);  // inside the 50 ms period
    TEST_ASSERT_EQUAL_INT(1, a.moves);
    m.tick(60);
    TEST_ASSERT_EQUAL_INT(2, a.moves);
    m.submit(MotionOwner::ManualHead, {20.3f, 5.2f}, 0.5f);  // within dead zone
    m.tick(200);
    TEST_ASSERT_EQUAL_INT(2, a.moves);
}

void test_suspended_writes_nothing()
{
    FakeActuator a;
    MotionController m(a, testConfig());
    m.setOwner(MotionOwner::ManualHead);
    m.submit(MotionOwner::ManualHead, {10, 5}, 0.5f);
    m.setSuspended(true);
    m.tick(0);
    TEST_ASSERT_EQUAL_INT(0, a.moves);
    TEST_ASSERT_FALSE(m.startSelfTest(0));
}

void test_selftest_runs_and_restores_owner()
{
    FakeActuator a;
    MotionController m(a, testConfig());
    m.setOwner(MotionOwner::ManualGaze);
    TEST_ASSERT_TRUE(m.startSelfTest(0));
    TEST_ASSERT_EQUAL(MotionOwner::Calibration, m.owner());
    TEST_ASSERT_FALSE(m.startSelfTest(0));  // already running
    TEST_ASSERT_FALSE(m.submit(MotionOwner::ManualGaze, {30, 5}, 0.5f));
    uint32_t t = 0;
    float min_yaw = 0, max_yaw = 0;
    for (; t < 10000 && m.selfTestActive(); t += 50) {
        m.tick(t);
        if (a.last.yaw_deg < min_yaw) min_yaw = a.last.yaw_deg;
        if (a.last.yaw_deg > max_yaw) max_yaw = a.last.yaw_deg;
    }
    TEST_ASSERT_FALSE(m.selfTestActive());
    TEST_ASSERT_EQUAL(MotionOwner::ManualGaze, m.owner());
    TEST_ASSERT_EQUAL_FLOAT(-20.0f, min_yaw);
    TEST_ASSERT_EQUAL_FLOAT(20.0f, max_yaw);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, a.last.yaw_deg);  // ends at neutral
}

// Servos that follow (read back = what was sent), or a pitch that stops at 15 (an end stop, a weak servo).
class ReadBackActuator : public FakeActuator {
public:
    bool readPose(HeadPose& out) override
    {
        out           = last;
        out.pitch_deg = out.pitch_deg > pitch_stop ? pitch_stop : out.pitch_deg;
        return true;
    }
    float pitch_stop = 1000.0f;
};

void test_selftest_checks_the_servos_got_there()
{
    {
        FakeActuator a;  // cannot read back: nothing checked
        MotionController m(a, testConfig());
        m.startSelfTest(0);
        for (uint32_t t = 0; t < 10000 && m.selfTestActive(); t += 50) m.tick(t);
        TEST_ASSERT_EQUAL_FLOAT(-1.0f, m.selfTestMissDeg());
        TEST_ASSERT_EQUAL_INT(1, m.selfTestRuns());
    }
    {
        ReadBackActuator a;
        MotionController m(a, testConfig());
        m.startSelfTest(0);
        for (uint32_t t = 0; t < 10000 && m.selfTestActive(); t += 50) m.tick(t);
        TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, m.selfTestMissDeg());
    }
    {
        ReadBackActuator a;
        a.pitch_stop = 15.0f;  // the up step asks for 30 (neutral 5 + 30, clamped to the 30 limit)
        MotionController m(a, testConfig());
        m.startSelfTest(0);
        for (uint32_t t = 0; t < 10000 && m.selfTestActive(); t += 50) m.tick(t);
        TEST_ASSERT_FLOAT_WITHIN(0.01f, 15.0f, m.selfTestMissDeg());
    }
}

void test_owner_change_cancels_selftest()
{
    FakeActuator a;
    MotionController m(a, testConfig());
    m.startSelfTest(0);
    m.setOwner(MotionOwner::ManualHead);
    TEST_ASSERT_FALSE(m.selfTestActive());
    TEST_ASSERT_EQUAL(MotionOwner::ManualHead, m.owner());
}

void test_gaze_maps_normalized_target()
{
    GazeConfig gc;
    gc.field_yaw_deg   = 60.0f;
    gc.field_pitch_deg = 20.0f;
    gc.neutral         = {0.0f, 5.0f};
    GazeController g(gc);
    HeadPose p = g.headPoseFor({-0.5f, 0.5f});
    TEST_ASSERT_EQUAL_FLOAT(-30.0f, p.yaw_deg);
    TEST_ASSERT_EQUAL_FLOAT(15.0f, p.pitch_deg);
    g.setTarget({3.0f, -3.0f});
    TEST_ASSERT_EQUAL_FLOAT(1.0f, g.target().x);
    TEST_ASSERT_EQUAL_FLOAT(-1.0f, g.target().y);
}

void test_rate_limiter()
{
    RateLimiter every;
    TEST_ASSERT_TRUE(every.due(0));
    TEST_ASSERT_TRUE(every.due(0));

    RateLimiter r(10.0f);  // 100 ms
    TEST_ASSERT_TRUE(r.due(5));
    TEST_ASSERT_FALSE(r.due(50));
    TEST_ASSERT_TRUE(r.due(105));
    // wrap-around of millis()
    RateLimiter w(10.0f);
    TEST_ASSERT_TRUE(w.due(0xFFFFFFF0u));
    TEST_ASSERT_FALSE(w.due(0xFFFFFFFFu));
    TEST_ASSERT_TRUE(w.due(0x00000060u));
}


// Run the controller for `ms` in 10 ms steps, remembering the highest pitch written.
static float runFor(MotionController& m, FakeActuator& a, uint32_t& now, uint32_t ms)
{
    float max_pitch = -1000.0f;
    for (uint32_t t = 0; t < ms; t += 10) {
        now += 10;
        m.tick(now);
        if (a.moves > 0 && a.last.pitch_deg > max_pitch) max_pitch = a.last.pitch_deg;
    }
    return max_pitch;
}

void test_tantrum_reaches_the_ceiling_and_returns()
{
    FakeActuator a;
    MotionController m(a, testConfig());
    uint32_t now = 0;
    m.setOwner(MotionOwner::ManualHead);
    m.submit(MotionOwner::ManualHead, {10.0f, 0.0f}, 0.5f);
    runFor(m, a, now, 200);

    Keyframe frames[gestures::kMaxFrames];
    const size_t n = gestures::headFrames(gestures::Gesture::Tantrum, 1.0f, frames, gestures::kMaxFrames);
    TEST_ASSERT_TRUE(n > 0);
    TEST_ASSERT_TRUE(m.startGesture(frames, n, now));
    TEST_ASSERT_EQUAL(MotionOwner::Gesture, m.owner());
    // Everyday limit is 30 in this config; the gesture may go to 45.
    const float peak = runFor(m, a, now, 5000);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 45.0f, peak);
    // Back where it started, and the previous owner has the head again.
    TEST_ASSERT_FALSE(m.gestureActive());
    TEST_ASSERT_EQUAL(MotionOwner::ManualHead, m.owner());
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 10.0f, a.last.yaw_deg);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, a.last.pitch_deg);
}

void test_everyday_limit_still_applies_outside_gestures()
{
    FakeActuator a;
    MotionController m(a, testConfig());
    uint32_t now = 0;
    m.setOwner(MotionOwner::ManualHead);
    m.submit(MotionOwner::ManualHead, {0.0f, 45.0f}, 0.5f);
    runFor(m, a, now, 200);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 30.0f, a.last.pitch_deg);
}

void test_command_cancels_gesture_and_returns_first()
{
    FakeActuator a;
    MotionController m(a, testConfig());
    uint32_t now = 0;
    Keyframe frames[gestures::kMaxFrames];
    const size_t n = gestures::headFrames(gestures::Gesture::Tantrum, 1.0f, frames, gestures::kMaxFrames);
    TEST_ASSERT_TRUE(m.startGesture(frames, n, now));
    runFor(m, a, now, 1100);  // into the look-up
    TEST_ASSERT_TRUE(a.last.pitch_deg > 30.0f);
    m.setOwner(MotionOwner::AutoTrack);  // e.g. an `auto` command
    TEST_ASSERT_FALSE(m.gestureActive());
    runFor(m, a, now, 200);
    TEST_ASSERT_TRUE(a.last.pitch_deg <= 30.0f);  // not left looking at the ceiling
}

void test_thinking_turns_toward_the_eyes_within_everyday_limits()
{
    FakeActuator a;
    MotionController m(a, testConfig());
    uint32_t now = 0;
    m.setOwner(MotionOwner::ManualHead);
    m.submit(MotionOwner::ManualHead, {0.0f, 0.0f}, 0.5f);
    runFor(m, a, now, 200);
    Keyframe frames[gestures::kMaxFrames];
    const size_t n = gestures::headFrames(gestures::Gesture::Thinking, 1.0f, frames, gestures::kMaxFrames);
    TEST_ASSERT_TRUE(m.startGesture(frames, n, now));
    runFor(m, a, now, 1000);
    // The thinking face looks up and to the robot's left: so does the head, ~15 degrees.
    TEST_ASSERT_TRUE(a.last.yaw_deg <= -14.0f && a.last.yaw_deg >= -18.0f);
    TEST_ASSERT_TRUE(a.last.pitch_deg > 0.0f && a.last.pitch_deg < 30.0f);
    runFor(m, a, now, 6000);
    TEST_ASSERT_FALSE(m.gestureActive());
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, a.last.yaw_deg);  // back
    // Lower intensity, smaller turn.
    const size_t n2 = gestures::headFrames(gestures::Gesture::Thinking, 0.0f, frames, gestures::kMaxFrames);
    TEST_ASSERT_EQUAL(n, n2);
    TEST_ASSERT_TRUE(frames[0].offset.yaw_deg > -10.0f && frames[0].offset.yaw_deg < 0.0f);
}

void test_nod_and_shake_are_small_and_return()
{
    for (const auto g : {gestures::Gesture::Nod, gestures::Gesture::Shake}) {
        FakeActuator a;
        MotionController m(a, testConfig());
        uint32_t now = 0;
        m.setOwner(MotionOwner::ManualHead);
        m.submit(MotionOwner::ManualHead, {0.0f, 0.0f}, 0.5f);
        runFor(m, a, now, 200);
        Keyframe frames[gestures::kMaxFrames];
        const size_t n = gestures::headFrames(g, 1.0f, frames, gestures::kMaxFrames);
        TEST_ASSERT_TRUE(n >= 5);  // long enough to read as a nod or a shake
        float most = 0.0f;
        for (size_t i = 0; i < n; ++i) {
            const float v = g == gestures::Gesture::Nod ? frames[i].offset.pitch_deg : frames[i].offset.yaw_deg;
            most = std::max(most, std::fabs(v));
            // A nod only dips, a shake only turns.
            TEST_ASSERT_EQUAL_FLOAT(0.0f, g == gestures::Gesture::Nod ? frames[i].offset.yaw_deg : frames[i].offset.pitch_deg);
        }
        TEST_ASSERT_TRUE(most >= 10.0f && most <= 15.0f);
        TEST_ASSERT_TRUE(m.startGesture(frames, n, now));
        runFor(m, a, now, 6000);
        TEST_ASSERT_FALSE(m.gestureActive());
        TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, a.last.yaw_deg);  // back where it was
        TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, a.last.pitch_deg);
    }
}

// M7 (2026-12-07): tilt, recoil, lean_in, look_away: within the everyday limits, back where they began,
// tilt and look_away to the side asked for, the eyes leading the look aside.
void test_new_gestures_stay_everyday_and_return()
{
    using G = gestures::Gesture;
    for (const auto g : {G::Tilt, G::Recoil, G::LeanIn, G::LookAway}) {
        for (const int side : {1, -1}) {
            FakeActuator a;
            MotionController m(a, testConfig());
            uint32_t now = 0;
            m.setOwner(MotionOwner::ManualHead);
            m.submit(MotionOwner::ManualHead, {5.0f, 20.0f}, 0.5f);
            runFor(m, a, now, 600);
            Keyframe frames[gestures::kMaxFrames];
            const size_t n = gestures::headFrames(g, 1.0f, frames, gestures::kMaxFrames, side);
            TEST_ASSERT_TRUE(n >= 2);
            float yaw = 0.0f, pitch = 0.0f;
            for (size_t i = 0; i < n; ++i) {
                if (std::fabs(frames[i].offset.yaw_deg) > std::fabs(yaw)) yaw = frames[i].offset.yaw_deg;
                if (std::fabs(frames[i].offset.pitch_deg) > std::fabs(pitch)) pitch = frames[i].offset.pitch_deg;
            }
            TEST_ASSERT_TRUE(std::fabs(yaw) <= 17.0f && std::fabs(pitch) <= 15.0f);  // small, no ceiling
            // The last frame comes back (a slow way home, not the automatic return's pace).
            TEST_ASSERT_EQUAL_FLOAT(0.0f, frames[n - 1].offset.yaw_deg);
            TEST_ASSERT_EQUAL_FLOAT(0.0f, frames[n - 1].offset.pitch_deg);
            switch (g) {
                case G::Tilt:
                case G::LookAway:
                    TEST_ASSERT_TRUE(yaw * side >= 10.0f && pitch > 0.0f);  // to that side and a little up
                    break;
                case G::Recoil:
                    TEST_ASSERT_TRUE(yaw == 0.0f && pitch >= 12.0f && frames[0].speed >= 0.9f);  // quick, back
                    break;
                default:  // lean_in
                    TEST_ASSERT_TRUE(yaw == 0.0f && pitch <= -8.0f && frames[0].speed <= 0.3f);  // slow, toward
                    break;
            }
            if (g == G::LookAway) TEST_ASSERT_TRUE(frames[0].eyes_x * side > 0.3f);  // the eyes go first
            TEST_ASSERT_TRUE(m.startGesture(frames, n, now));
            runFor(m, a, now, 8000);
            TEST_ASSERT_FALSE(m.gestureActive());
            TEST_ASSERT_FLOAT_WITHIN(0.01f, 5.0f, a.last.yaw_deg);
            TEST_ASSERT_FLOAT_WITHIN(0.01f, 20.0f, a.last.pitch_deg);
        }
    }
    // Smaller at a low intensity.
    Keyframe lo[gestures::kMaxFrames], hi[gestures::kMaxFrames];
    gestures::headFrames(gestures::Gesture::Recoil, 0.0f, lo, gestures::kMaxFrames);
    gestures::headFrames(gestures::Gesture::Recoil, 1.0f, hi, gestures::kMaxFrames);
    TEST_ASSERT_TRUE(lo[0].offset.pitch_deg < hi[0].offset.pitch_deg);
}

// The first phrase of a turn sometimes looks aside (instead of a beat), later phrases never.
void test_speech_may_look_away_at_the_first_phrase_only()
{
    int looks = 0;
    for (uint32_t seed = 1; seed <= 200; ++seed) {
        gestures::SpeechBehaviour sb(seed);
        uint32_t now = 1000;
        sb.start(now);
        const auto first = sb.phrase(now);
        if (first.look_away) {
            ++looks;
            TEST_ASSERT_FALSE(first.beat);
        }
        for (int i = 0; i < 10; ++i) {
            now += 1500;
            TEST_ASSERT_FALSE(sb.phrase(now).look_away);
        }
        sb.start(now);  // a repeated start in the same turn is no new turn
        TEST_ASSERT_FALSE(sb.phrase(now + 100).look_away);
        sb.stop(now + 200);
        sb.start(now + 5000);  // the next turn may again
    }
    TEST_ASSERT_TRUE(looks >= 60 && looks <= 120);  // ~45 %
}

// Hold still (2026-12-07): nothing moves the head, a running gesture stops, nothing new starts; let go,
// it moves on from where it stopped.
void test_held_head_does_not_move()
{
    FakeActuator a;
    MotionController m(a, testConfig());
    uint32_t now = 0;
    m.setOwner(MotionOwner::ManualHead);
    m.submit(MotionOwner::ManualHead, {0.0f, 10.0f}, 0.5f);
    runFor(m, a, now, 1500);
    Keyframe frames[gestures::kMaxFrames];
    const size_t n = gestures::headFrames(gestures::Gesture::Shake, 1.0f, frames, gestures::kMaxFrames);
    TEST_ASSERT_TRUE(m.startGesture(frames, n, now));
    runFor(m, a, now, 200);
    m.setHeld(true);
    TEST_ASSERT_TRUE(m.held() && !m.gestureActive());
    TEST_ASSERT_TRUE(m.owner() == MotionOwner::ManualHead);  // the gesture's owner given back
    const int moves = a.moves;
    TEST_ASSERT_FALSE(m.startGesture(frames, n, now));
    TEST_ASSERT_FALSE(m.startSelfTest(now));
    m.submit(MotionOwner::ManualHead, {30.0f, 20.0f}, 0.5f);  // accepted, but not played
    runFor(m, a, now, 2000);
    TEST_ASSERT_EQUAL(moves, a.moves);
    m.setHeld(false);
    m.submit(MotionOwner::ManualHead, {30.0f, 20.0f}, 0.5f);
    runFor(m, a, now, 3000);
    TEST_ASSERT_TRUE(a.moves > moves);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 30.0f, a.last.yaw_deg);
}

// ---------------------------------------------------------------- smooth moves (HeadTrajectory, 2026-12-06)

// A 30 deg turn at speed 0.4 (60 deg/s): eases in (no jolt), no overshoot, arrives in reasonable time.
void test_trajectory_eases_in_and_out_without_overshoot()
{
    TrajectoryConfig tc;
    HeadTrajectory t(tc);
    t.reset({0.0f, 0.0f});
    const float dt = 0.02f;
    float prev_p = 0.0f, prev_v = 0.0f, prev_a = 0.0f, max_p = 0.0f;
    float first_v = -1.0f;
    int steps = 0;
    for (; steps < 200; ++steps) {
        const float p = t.step({30.0f, 0.0f}, 0.4f, dt).yaw_deg;
        const float v = (p - prev_p) / dt;
        const float a = (v - prev_v) / dt;
        if (first_v < 0.0f) first_v = v;
        // The acceleration never jumps by more than the jerk allows (plus rounding).
        TEST_ASSERT_TRUE(std::fabs(a - prev_a) <= tc.jerk_deg_s3 * dt * 1.05f + 1.0f || steps < 2);
        TEST_ASSERT_TRUE(std::fabs(a) <= tc.accel_deg_s2 * 1.05f + 1.0f);
        TEST_ASSERT_TRUE(v <= 0.4f * tc.rate_deg_s * 1.08f);  // a touch over while the acceleration ramps down
        max_p  = std::max(max_p, p);
        prev_p = p;
        prev_v = v;
        prev_a = a;
        if (!t.moving() && p == 30.0f) break;
    }
    TEST_ASSERT_TRUE(first_v < 5.0f);           // the first step creeps: an eased start, not a jolt
    TEST_ASSERT_TRUE(max_p <= 30.0f + 0.1f);    // no overshoot
    TEST_ASSERT_EQUAL_FLOAT(30.0f, t.pose().yaw_deg);
    TEST_ASSERT_TRUE(steps * dt < 1.2f);        // 30 deg at 60 deg/s: about 0.5 s plus the ramps
}

// A new goal mid-move bends the path: the speed carries on, no stop and restart.
void test_trajectory_retarget_mid_move_keeps_moving()
{
    HeadTrajectory t;
    t.reset({0.0f, 0.0f});
    const float dt = 0.02f;
    float p = 0.0f, prev = 0.0f;
    for (int i = 0; i < 20; ++i) {
        prev = p;
        p    = t.step({30.0f, 0.0f}, 0.5f, dt).yaw_deg;
    }
    const float v_before = (p - prev) / dt;
    prev = p;
    p    = t.step({40.0f, 0.0f}, 0.5f, dt).yaw_deg;  // the person moved on
    const float v_after = (p - prev) / dt;
    TEST_ASSERT_TRUE(v_before > 20.0f);
    TEST_ASSERT_FLOAT_WITHIN(v_before * 0.15f, v_before, v_after);
}

MotionConfig smoothConfig()
{
    MotionConfig c = testConfig();
    c.smooth         = true;
    c.head_update_hz = 50.0f;
    return c;
}

void test_smooth_controller_streams_poses_at_full_follow_speed()
{
    FakeActuator a;
    MotionController m(a, smoothConfig());
    uint32_t now = 0;
    m.setOwner(MotionOwner::ManualHead);
    m.submit(MotionOwner::ManualHead, {0.0f, 5.0f}, 0.5f);
    runFor(m, a, now, 100);  // the first pose: here
    const int before = a.moves;
    m.submit(MotionOwner::ManualHead, {20.0f, 5.0f}, 0.4f);
    runFor(m, a, now, 60);
    TEST_ASSERT_TRUE(a.moves > before);
    TEST_ASSERT_TRUE(a.last.yaw_deg > 0.0f && a.last.yaw_deg < 5.0f);  // on its way, eased
    TEST_ASSERT_EQUAL_FLOAT(1.0f, a.last_speed);                        // the BSP spring just follows
    runFor(m, a, now, 2000);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 20.0f, a.last.yaw_deg);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 20.0f, m.commanded().yaw_deg);
    const int settled = a.moves;
    m.submit(MotionOwner::ManualHead, {20.3f, 5.2f}, 0.4f);  // within the dead zone: stays
    runFor(m, a, now, 300);
    TEST_ASSERT_EQUAL_INT(settled, a.moves);
}

class LimpActuator : public FakeActuator {
public:
    bool readPose(HeadPose& out) override
    {
        out = real;
        ++reads;
        return true;
    }
    HeadPose real{-25.0f, 10.0f};
    int reads = 0;
};

void test_smooth_move_after_limp_starts_where_the_head_is()
{
    LimpActuator a;
    MotionController m(a, smoothConfig());
    uint32_t now = 0;
    m.setOwner(MotionOwner::ManualHead);
    m.submit(MotionOwner::ManualHead, {0.0f, 5.0f}, 0.4f);
    now += 20;
    m.tick(now);
    TEST_ASSERT_TRUE(a.reads >= 1);
    // The first pose is next to where the limp head really was, not at the target.
    TEST_ASSERT_TRUE(a.last.yaw_deg < -24.0f);
}

void test_gestures_keep_their_size_with_smooth_moves()
{
    for (const auto g : {gestures::Gesture::Nod, gestures::Gesture::Shake}) {
        FakeActuator a;
        MotionController m(a, smoothConfig());
        uint32_t now = 0;
        m.setOwner(MotionOwner::ManualHead);
        m.submit(MotionOwner::ManualHead, {0.0f, 10.0f}, 0.5f);
        runFor(m, a, now, 200);
        Keyframe frames[gestures::kMaxFrames];
        const size_t n = gestures::headFrames(g, 1.0f, frames, gestures::kMaxFrames);
        float want = 0.0f;
        for (size_t i = 0; i < n; ++i) {
            want = std::max(want, std::fabs(g == gestures::Gesture::Nod ? frames[i].offset.pitch_deg
                                                                       : frames[i].offset.yaw_deg));
        }
        TEST_ASSERT_TRUE(m.startGesture(frames, n, now));
        float most = 0.0f;
        for (int i = 0; i < 600 && m.gestureActive(); ++i) {
            now += 10;
            m.tick(now);
            const float d = g == gestures::Gesture::Nod ? std::fabs(a.last.pitch_deg - 10.0f) : std::fabs(a.last.yaw_deg);
            most = std::max(most, d);
        }
        TEST_ASSERT_FALSE(m.gestureActive());
        TEST_ASSERT_TRUE(most >= want * 0.75f);  // still reads as a nod / a shake
        runFor(m, a, now, 1500);
        TEST_ASSERT_FLOAT_WITHIN(0.05f, 0.0f, a.last.yaw_deg);  // back where it was
        TEST_ASSERT_FLOAT_WITHIN(0.05f, 10.0f, a.last.pitch_deg);
    }
}

// M5 slice E: beats at the ends of phrases are small and rare, and the head comes back.
void test_speech_beats_are_small_rare_and_return()
{
    gestures::SpeechBehaviour sb(1234);
    uint32_t now = 1000;
    sb.start(now);
    TEST_ASSERT_TRUE(sb.speaking(now));
    int beats = 0, blinks = 0;
    uint32_t last_beat = 0;
    bool any = false;
    for (int i = 0; i < 40; ++i, now += 1200) {  // a sentence every 1.2 s
        const auto a = sb.phrase(now);
        if (a.beat) {
            if (any) TEST_ASSERT_TRUE(now - last_beat >= gestures::SpeechBehaviour::kMinBeatGapMs);
            last_beat = now;
            any       = true;
            ++beats;
        }
        blinks += a.blink ? 1 : 0;
    }
    TEST_ASSERT_TRUE(beats >= 5 && beats <= 20);   // some, never every sentence
    TEST_ASSERT_TRUE(blinks >= 10 && blinks <= 35);
    sb.stop(now);
    TEST_ASSERT_FALSE(sb.speaking(now));
    sb.start(now);
    TEST_ASSERT_FALSE(sb.speaking(now + gestures::SpeechBehaviour::kTimeoutMs + 1));  // no stop came

    for (int k = 0; k < 20; ++k) {
        Keyframe frames[4];
        const size_t n = sb.beatFrames(frames, 4);
        TEST_ASSERT_EQUAL(2, n);
        const float most = std::max(std::fabs(frames[0].offset.yaw_deg), std::fabs(frames[0].offset.pitch_deg));
        TEST_ASSERT_TRUE(most >= 2.5f && most < 4.0f);  // a few degrees
        TEST_ASSERT_TRUE(frames[0].offset.yaw_deg == 0.0f || frames[0].offset.pitch_deg == 0.0f);
        FakeActuator a;
        MotionController m(a, testConfig());
        uint32_t t = 0;
        m.setOwner(MotionOwner::ManualHead);
        m.submit(MotionOwner::ManualHead, {5.0f, 10.0f}, 0.5f);
        runFor(m, a, t, 400);
        TEST_ASSERT_TRUE(m.startGesture(frames, n, t));
        runFor(m, a, t, 2000);
        TEST_ASSERT_FALSE(m.gestureActive());
        TEST_ASSERT_FLOAT_WITHIN(0.01f, 5.0f, a.last.yaw_deg);  // back where it was
        TEST_ASSERT_FLOAT_WITHIN(0.01f, 10.0f, a.last.pitch_deg);
    }
}

void test_a_nod_replaces_a_running_gesture_and_returns_to_its_origin()
{
    FakeActuator a;
    MotionController m(a, testConfig());
    uint32_t now = 0;
    m.setOwner(MotionOwner::ManualHead);
    m.submit(MotionOwner::ManualHead, {0.0f, 0.0f}, 0.5f);
    runFor(m, a, now, 200);
    Keyframe thinking[gestures::kMaxFrames], nod[gestures::kMaxFrames];
    const size_t nt = gestures::headFrames(gestures::Gesture::Thinking, 1.0f, thinking, gestures::kMaxFrames);
    TEST_ASSERT_TRUE(m.startGesture(thinking, nt, now));
    runFor(m, a, now, 1000);  // turned toward the thinking eyes
    TEST_ASSERT_TRUE(a.last.yaw_deg < -5.0f);
    const size_t nn = gestures::headFrames(gestures::Gesture::Nod, 1.0f, nod, gestures::kMaxFrames);
    TEST_ASSERT_FALSE(m.startGesture(nod, nn, now));  // the plain start still refuses
    TEST_ASSERT_TRUE(m.replaceGesture(nod, nn, now));
    runFor(m, a, now, 6000);
    TEST_ASSERT_FALSE(m.gestureActive());
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, a.last.yaw_deg);  // back where the thinking turn began
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, a.last.pitch_deg);
    TEST_ASSERT_TRUE(m.owner() == MotionOwner::ManualHead);
}

void test_gesture_refused_during_selftest_and_frames_tell_the_eyes()
{
    FakeActuator a;
    MotionController m(a, testConfig());
    Keyframe frames[gestures::kMaxFrames];
    const size_t n = gestures::headFrames(gestures::Gesture::Tantrum, 0.5f, frames, gestures::kMaxFrames);
    TEST_ASSERT_TRUE(m.startSelfTest(0));
    TEST_ASSERT_FALSE(m.startGesture(frames, n, 0));
    TEST_ASSERT_EQUAL(0, gestures::headFrames(gestures::Gesture::Tantrum, 1.0f, frames, 2));  // no room
    bool eyes_up = false;
    for (size_t i = 0; i < n; ++i) eyes_up = eyes_up || frames[i].eyes_y > 0.9f;
    TEST_ASSERT_TRUE(eyes_up);  // the look-up rolls the eyes up
}

int main(int, char**)
{
    UNITY_BEGIN();
    RUN_TEST(test_default_owner_is_auto_track_and_idle);
    RUN_TEST(test_only_owner_may_submit);
    RUN_TEST(test_owner_change_drops_stale_target);
    RUN_TEST(test_clamps_to_soft_limits);
    RUN_TEST(test_rate_limit_and_deadzone);
    RUN_TEST(test_suspended_writes_nothing);
    RUN_TEST(test_selftest_runs_and_restores_owner);
    RUN_TEST(test_owner_change_cancels_selftest);
    RUN_TEST(test_selftest_checks_the_servos_got_there);
    RUN_TEST(test_gaze_maps_normalized_target);
    RUN_TEST(test_rate_limiter);
    RUN_TEST(test_tantrum_reaches_the_ceiling_and_returns);
    RUN_TEST(test_everyday_limit_still_applies_outside_gestures);
    RUN_TEST(test_command_cancels_gesture_and_returns_first);
    RUN_TEST(test_gesture_refused_during_selftest_and_frames_tell_the_eyes);
    RUN_TEST(test_nod_and_shake_are_small_and_return);
    RUN_TEST(test_speech_beats_are_small_rare_and_return);
    RUN_TEST(test_new_gestures_stay_everyday_and_return);
    RUN_TEST(test_held_head_does_not_move);
    RUN_TEST(test_speech_may_look_away_at_the_first_phrase_only);
    RUN_TEST(test_a_nod_replaces_a_running_gesture_and_returns_to_its_origin);
    RUN_TEST(test_thinking_turns_toward_the_eyes_within_everyday_limits);
    RUN_TEST(test_trajectory_eases_in_and_out_without_overshoot);
    RUN_TEST(test_trajectory_retarget_mid_move_keeps_moving);
    RUN_TEST(test_smooth_controller_streams_poses_at_full_follow_speed);
    RUN_TEST(test_smooth_move_after_limp_starts_where_the_head_is);
    RUN_TEST(test_gestures_keep_their_size_with_smooth_moves);
    return UNITY_END();
}
