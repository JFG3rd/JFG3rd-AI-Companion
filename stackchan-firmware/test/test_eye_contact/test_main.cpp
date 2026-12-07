// EyeContact: the face direction from the stamp, the gate to the radar target, limits, smoothing, fading.
#include <unity.h>

#include "EyeContact.h"

using namespace eyecontact;

void setUp() {}
void tearDown() {}

namespace {
Face faceAt(float x, float y, float yaw = 0.0f, float pitch = 0.0f, float score = 0.9f)
{
    Face f;
    f.x = x;
    f.y = y;
    f.yaw_deg = yaw;
    f.pitch_deg = pitch;
    f.score = score;
    return f;
}
// Runs the update long enough to settle (2 s at tau 0.35 s).
const Correction& settle(EyeContact& e, float ry, float rp, uint32_t& now)
{
    const Correction* c = nullptr;
    for (int i = 0; i < 40; ++i) {
        now += 50;
        c = &e.update(ry, rp, now, 0.05f);
    }
    return *c;
}
}  // namespace

void test_centre_face_on_the_radar_target_needs_no_correction()
{
    EyeContact e;
    uint32_t now = 1000;
    e.face(faceAt(0, 0, 5.0f, 10.0f), now);
    const Correction& c = settle(e, 5.0f, 10.0f, now);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, c.yaw_deg);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, c.pitch_deg);
}

void test_face_just_outside_the_default_gate()
{
    EyeContact e;  // gate 15 deg
    uint32_t now = 1000;
    const Correction* c = nullptr;
    for (int i = 0; i < 18; ++i) {
        // Half way to the right edge: atan(0.5 * tan(31 deg)) = 16.8 deg, just outside the gate.
        e.face(faceAt(0.5f, 0.0f), now);
        now += 50;
        c = &e.update(0.0f, 0.0f, now, 0.05f);
    }
    TEST_ASSERT_FALSE(c->active);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, c->yaw_deg);
    TEST_ASSERT_FLOAT_WITHIN(0.2f, 16.8f, e.faceYaw());
}

void test_correction_values_and_limit()
{
    Config cfg;
    cfg.gate_deg = 30.0f;
    EyeContact e(cfg);
    uint32_t now = 1000;
    const Correction* c = nullptr;
    for (int i = 0; i < 40; ++i) {
        e.face(faceAt(0.25f, -0.25f), now);  // 8.5 deg right, 6.1 deg up
        now += 50;
        c = &e.update(0.0f, 0.0f, now, 0.05f);
    }
    TEST_ASSERT_TRUE(c->active);
    TEST_ASSERT_FLOAT_WITHIN(0.3f, 8.5f, c->yaw_deg);
    TEST_ASSERT_FLOAT_WITHIN(0.3f, 6.1f, c->pitch_deg);
    for (int i = 0; i < 40; ++i) {
        e.face(faceAt(0.9f, 0.0f), now);  // ~28 deg right: inside this gate, limited to 10
        now += 50;
        c = &e.update(0.0f, 0.0f, now, 0.05f);
    }
    TEST_ASSERT_FLOAT_WITHIN(0.1f, 10.0f, c->yaw_deg);
}

void test_face_far_from_the_radar_target_is_ignored()
{
    EyeContact e;
    uint32_t now = 1000;
    e.face(faceAt(0, 0, 30.0f, 0.0f), now);  // 30 deg from the radar's direction: someone else
    const Correction& c = e.update(0.0f, 0.0f, now + 50, 0.05f);
    TEST_ASSERT_FALSE(c.active);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, c.yaw_deg);
}

void test_stamp_pose_is_used_not_the_current_one()
{
    Config cfg;
    cfg.gate_deg = 30.0f;
    EyeContact e(cfg);
    uint32_t now = 1000;
    // The frame was taken with the head at yaw 10; the face was in the centre -> the face is at yaw 10.
    const Correction* c = nullptr;
    for (int i = 0; i < 40; ++i) {
        e.face(faceAt(0, 0, 10.0f, 0.0f), now);
        now += 50;
        c = &e.update(4.0f, 0.0f, now, 0.05f);  // the radar says 4
    }
    TEST_ASSERT_FLOAT_WITHIN(0.2f, 6.0f, c->yaw_deg);
    TEST_ASSERT_FLOAT_WITHIN(0.1f, 10.0f, e.faceYaw());
}

void test_stale_face_fades_out()
{
    Config cfg;
    cfg.gate_deg = 30.0f;
    EyeContact e(cfg);
    uint32_t now = 1000;
    for (int i = 0; i < 40; ++i) {
        e.face(faceAt(0.25f, 0.0f), now);
        now += 50;
        e.update(0.0f, 0.0f, now, 0.05f);
    }
    TEST_ASSERT_TRUE(e.correction().yaw_deg > 8.0f);
    now += 1500;  // no face for 1.5 s
    const Correction& c = settle(e, 0.0f, 0.0f, now);
    TEST_ASSERT_FALSE(c.active);
    TEST_ASSERT_FLOAT_WITHIN(0.2f, 0.0f, c.yaw_deg);
}

void test_low_score_and_disabled_are_ignored()
{
    EyeContact e;
    uint32_t now = 1000;
    e.face(faceAt(0.1f, 0, 0, 0, 0.3f), now);
    TEST_ASSERT_FALSE(e.hasFace());
    e.setEnabled(false);
    e.face(faceAt(0.1f, 0), now);
    TEST_ASSERT_FALSE(e.hasFace());
    TEST_ASSERT_FALSE(e.update(0, 0, now, 0.05f).active);
}

void test_none_and_idle_fade()
{
    Config cfg;
    cfg.gate_deg = 30.0f;
    EyeContact e(cfg);
    uint32_t now = 1000;
    for (int i = 0; i < 40; ++i) {
        e.face(faceAt(0.25f, 0.0f), now);
        now += 50;
        e.update(0.0f, 0.0f, now, 0.05f);
    }
    e.none(now);
    TEST_ASSERT_FALSE(e.hasFace());
    for (int i = 0; i < 40; ++i) e.idle(0.05f);
    TEST_ASSERT_FLOAT_WITHIN(0.1f, 0.0f, e.correction().yaw_deg);
}

void test_dead_zone_holds_small_changes()
{
    Config cfg;
    cfg.gate_deg = 30.0f;
    EyeContact e(cfg);
    uint32_t now = 1000;
    for (int i = 0; i < 60; ++i) {
        e.face(faceAt(0.25f, 0.0f), now);
        now += 50;
        e.update(0.0f, 0.0f, now, 0.05f);
    }
    const float before = e.correction().yaw_deg;
    for (int i = 0; i < 60; ++i) {
        e.face(faceAt(0.27f, 0.0f), now);  // ~0.6 deg more: inside the 1 deg dead zone
        now += 50;
        e.update(0.0f, 0.0f, now, 0.05f);
    }
    TEST_ASSERT_FLOAT_WITHIN(0.05f, before, e.correction().yaw_deg);
}

// The radar has no height: a face far above its guess still counts in pitch (wide pitch gate and limit), while
// the yaw gate stays tight (user, 2026-12-07: the head stopped ~35 deg up).
void test_high_face_is_followed_in_pitch()
{
    Config cfg;
    cfg.gate_pitch_deg     = 75.0f;
    cfg.max_corr_pitch_deg = 75.0f;
    EyeContact e(cfg);
    uint32_t now = 1000;
    const Correction* c = nullptr;
    for (int i = 0; i < 60; ++i) {
        // The head was at 40 up; the face near the top of the picture: atan(0.8 * tan(24 deg)) = 19.6 deg more.
        e.face(faceAt(0.0f, -0.8f, 0.0f, 40.0f), now);
        now += 50;
        c = &e.update(0.0f, 19.0f, now, 0.05f);  // the radar's guess: 19 up
    }
    TEST_ASSERT_TRUE(c->active);
    TEST_ASSERT_FLOAT_WITHIN(0.3f, 40.6f, c->pitch_deg);
    // The same height with the default (narrow) pitch gate: ignored.
    EyeContact narrow;
    now = 1000;
    for (int i = 0; i < 20; ++i) {
        narrow.face(faceAt(0.0f, -0.8f, 0.0f, 40.0f), now);
        now += 50;
        c = &narrow.update(0.0f, 19.0f, now, 0.05f);
    }
    TEST_ASSERT_FALSE(c->active);
}

int main(int, char**)
{
    UNITY_BEGIN();
    RUN_TEST(test_centre_face_on_the_radar_target_needs_no_correction);
    RUN_TEST(test_face_just_outside_the_default_gate);
    RUN_TEST(test_correction_values_and_limit);
    RUN_TEST(test_face_far_from_the_radar_target_is_ignored);
    RUN_TEST(test_stamp_pose_is_used_not_the_current_one);
    RUN_TEST(test_stale_face_fades_out);
    RUN_TEST(test_low_score_and_disabled_are_ignored);
    RUN_TEST(test_none_and_idle_fade);
    RUN_TEST(test_dead_zone_holds_small_changes);
    RUN_TEST(test_high_face_is_followed_in_pitch);
    return UNITY_END();
}
