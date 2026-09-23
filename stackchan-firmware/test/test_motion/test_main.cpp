// Host tests for motion ownership, gaze mapping and rate limiting.
//   pio test -e native -f test_motion
#include <unity.h>

#include "GazeController.h"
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
    RUN_TEST(test_gaze_maps_normalized_target);
    RUN_TEST(test_rate_limiter);
    return UNITY_END();
}
