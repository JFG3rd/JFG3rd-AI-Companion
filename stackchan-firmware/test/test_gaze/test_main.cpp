// GazeController: eyes first, the head follows, the eyes recentre.
#include <unity.h>

#include <cmath>

#include "GazeController.h"

void setUp() {}
void tearDown() {}

namespace {
GazeConfig cfg()
{
    GazeConfig c;
    c.limits = {-60.0f, 60.0f, 0.0f, 25.0f};
    return c;
}
}  // namespace

void test_eyes_lead_and_the_head_lags()
{
    GazeController g(cfg());
    uint32_t now = 1000;
    g.update(now);
    g.setDirection(20.0f, 0.0f);
    const GazeOutput& first = g.update(now += 33);
    TEST_ASSERT_FALSE(first.move);                      // the head waits ...
    TEST_ASSERT_FLOAT_WITHIN(0.05f, 0.8f, first.eye_x); // ... the eyes are already there (20 of 25 deg)
    bool moved = false;
    uint32_t moved_at = 0;
    for (int i = 0; i < 10 && !moved; ++i) {
        const GazeOutput& o = g.update(now += 33);
        if (o.move) {
            moved    = true;
            moved_at = now;
            TEST_ASSERT_FLOAT_WITHIN(0.01f, 20.0f, o.pose.yaw_deg);
            TEST_ASSERT_TRUE(o.speed >= 0.15f && o.speed <= 0.6f);
        }
    }
    TEST_ASSERT_TRUE(moved);
    TEST_ASSERT_TRUE(moved_at - 1033 >= 150 && moved_at - 1033 <= 250);
    // The eyes recentre as the head arrives.
    for (int i = 0; i < 90; ++i) g.update(now += 33);
    TEST_ASSERT_FLOAT_WITHIN(0.05f, 0.0f, g.update(now += 33).eye_x);
    TEST_ASSERT_FLOAT_WITHIN(0.5f, 20.0f, g.headEstimate().yaw_deg);
}

void test_small_changes_move_only_the_eyes()
{
    GazeController g(cfg());
    uint32_t now = 0;
    g.update(now);
    g.setDirection(2.0f, 0.0f);  // inside the dead zone
    for (int i = 0; i < 30; ++i) {
        const GazeOutput& o = g.update(now += 33);
        TEST_ASSERT_FALSE(o.move);
        TEST_ASSERT_FLOAT_WITHIN(0.01f, 2.0f / 25.0f, o.eye_x);
    }
}

void test_beyond_the_head_limits_the_eyes_take_the_rest()
{
    GazeController g(cfg());
    uint32_t now = 0;
    g.update(now);
    g.setDirection(75.0f, -10.0f);  // further right than the head goes, and below level
    HeadPose submitted;
    for (int i = 0; i < 200; ++i) {
        const GazeOutput& o = g.update(now += 33);
        if (o.move) submitted = o.pose;
    }
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 60.0f, submitted.yaw_deg);   // clamped
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, submitted.pitch_deg);  // the head cannot look down
    const GazeOutput& o = g.update(now += 33);
    TEST_ASSERT_FLOAT_WITHIN(0.05f, 15.0f / 25.0f, o.eye_x);     // 15 deg more with the eyes
    TEST_ASSERT_FLOAT_WITHIN(0.05f, -10.0f / 15.0f, o.eye_y);    // and the eyes look down
}

void test_a_walking_target_is_followed_without_new_lags()
{
    GazeController g(cfg());
    uint32_t now = 0;
    g.update(now);
    int moves = 0;
    for (int i = 0; i < 150; ++i) {  // 5 s, the direction sweeps 40 deg
        g.setDirection(-20.0f + 40.0f * i / 150.0f, 5.0f);
        if (g.update(now += 33).move) ++moves;
    }
    TEST_ASSERT_TRUE(moves >= 5);                                    // keeps being updated
    TEST_ASSERT_FLOAT_WITHIN(6.0f, 20.0f, g.headEstimate().yaw_deg); // and keeps up
}

void test_direction_to_a_person()
{
    HeadPose p = GazeController::directionTo(0.0f, 1000.0f, 350.0f);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, p.yaw_deg);
    TEST_ASSERT_FLOAT_WITHIN(0.2f, 19.3f, p.pitch_deg);   // close: looks up more
    p = GazeController::directionTo(1000.0f, 1000.0f, 350.0f);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 45.0f, p.yaw_deg);    // to the robot's right
    TEST_ASSERT_FLOAT_WITHIN(0.2f, 13.9f, p.pitch_deg);   // further away: less
    p = GazeController::directionTo(-500.0f, 2000.0f, 0.0f);
    TEST_ASSERT_TRUE(p.yaw_deg < -13.0f && p.yaw_deg > -15.0f);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, p.pitch_deg);   // faces level
    p = GazeController::directionTo(0.0f, 1000.0f, -350.0f);
    TEST_ASSERT_TRUE(p.pitch_deg < -19.0f);               // faces below
}

void test_look_target_and_sync()
{
    GazeConfig c = cfg();
    c.neutral    = {0.0f, 5.0f};
    GazeController g(c);
    g.setTarget({0.5f, 0.0f});
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 30.0f, g.direction().yaw_deg);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 5.0f, g.direction().pitch_deg);
    g.syncHead({30.0f, 5.0f});  // the head is already there
    uint32_t now = 0;
    g.update(now);
    const GazeOutput& o = g.update(now += 33);
    TEST_ASSERT_FALSE(o.move);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, o.eye_x);
}

int main(int, char**)
{
    UNITY_BEGIN();
    RUN_TEST(test_eyes_lead_and_the_head_lags);
    RUN_TEST(test_small_changes_move_only_the_eyes);
    RUN_TEST(test_beyond_the_head_limits_the_eyes_take_the_rest);
    RUN_TEST(test_a_walking_target_is_followed_without_new_lags);
    RUN_TEST(test_direction_to_a_person);
    RUN_TEST(test_look_target_and_sync);
    return UNITY_END();
}
