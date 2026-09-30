// RadarCalibration: sensor -> body coordinates and merging radar_cal updates.
#include <unity.h>

#include <cmath>

#include "RadarCalibration.h"

void setUp() {}
void tearDown() {}

namespace {
void expectBody(const RadarCalibration& c, int16_t x, int16_t y, int ex, int ey, int tol = 2)
{
    int16_t bx = 0, by = 0;
    c.apply(x, y, bx, by);
    TEST_ASSERT_INT_WITHIN(tol, ex, bx);
    TEST_ASSERT_INT_WITHIN(tol, ey, by);
}
}  // namespace

void test_identity_by_default()
{
    RadarCalibration c;
    expectBody(c, 300, 1500, 300, 1500, 0);
    expectBody(c, -32768, 32767, -32768, 32767, 0);
}

void test_sign_flips_left_and_right()
{
    RadarCalibration c;
    c.x_sign = -1;
    expectBody(c, 400, 1200, -400, 1200, 0);
}

void test_aim_turns_a_point_straight_ahead_back_to_zero()
{
    // Radar turned 10 degrees to the robot's left: a person straight ahead at
    // 1.5 m shows up to the radar's right.
    RadarCalibration c;
    c.aim_deg      = 10.0f;
    const float a  = 10.0f * 3.14159265f / 180.0f;
    const int16_t x = static_cast<int16_t>(std::lround(1500.0f * std::sin(a)));
    const int16_t y = static_cast<int16_t>(std::lround(1500.0f * std::cos(a)));
    expectBody(c, x, y, 0, 1500);
}

void test_offset_moves_the_origin_to_the_head()
{
    // Radar 150 mm to the robot's left of the head and 40 mm in front of it.
    RadarCalibration c;
    c.offset_x_mm = -150;
    c.offset_y_mm = 40;
    expectBody(c, 150, 1460, 0, 1500, 0);
}

void test_everything_together_and_clamping()
{
    RadarCalibration c;
    c.x_sign      = -1;
    c.aim_deg     = -20.0f;
    c.offset_x_mm = 100;
    c.offset_y_mm = -60;
    // Build the sensor reading of a known body point, then map it back.
    const float bx = 700.0f, by = 2000.0f;
    const float a  = -20.0f * 3.14159265f / 180.0f;
    const float px = bx - 100.0f, py = by + 60.0f;              // remove the offset
    const float sx = px * std::cos(a) + py * std::sin(a);        // rotate by -aim
    const float sy = -px * std::sin(a) + py * std::cos(a);
    expectBody(c, static_cast<int16_t>(std::lround(-sx)), static_cast<int16_t>(std::lround(sy)), 700, 2000);
    c.offset_x_mm = 2000;
    c.aim_deg     = 0.0f;
    c.x_sign      = 1;
    int16_t ox = 0, oy = 0;
    c.apply(32000, 0, ox, oy);
    TEST_ASSERT_EQUAL_INT(32767, ox);
}

void test_merge_partial_reset_and_calibrated_flag()
{
    RadarCalibration defaults;
    RadarCalibration c;
    TEST_ASSERT_FALSE(c.calibrated);
    proto::RadarCalUpdate u;
    u.has_aim_deg = true;
    u.aim_deg     = 5.0f;
    c.merge(u, defaults);
    TEST_ASSERT_TRUE(c.calibrated);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 5.0f, c.aim_deg);
    TEST_ASSERT_EQUAL_INT(1, c.x_sign);

    proto::RadarCalUpdate v;
    v.has_x_sign = true;
    v.x_sign     = -1;
    c.merge(v, defaults);
    TEST_ASSERT_EQUAL_INT(-1, c.x_sign);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 5.0f, c.aim_deg);  // kept

    proto::RadarCalUpdate r;
    r.reset = true;
    c.merge(r, defaults);
    TEST_ASSERT_FALSE(c.calibrated);
    TEST_ASSERT_EQUAL_INT(1, c.x_sign);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, c.aim_deg);

    const proto::RadarCalReport rep = c.report();
    TEST_ASSERT_TRUE(rep.present);
    TEST_ASSERT_FALSE(rep.calibrated);
}

int main(int, char**)
{
    UNITY_BEGIN();
    RUN_TEST(test_identity_by_default);
    RUN_TEST(test_sign_flips_left_and_right);
    RUN_TEST(test_aim_turns_a_point_straight_ahead_back_to_zero);
    RUN_TEST(test_offset_moves_the_origin_to_the_head);
    RUN_TEST(test_everything_together_and_clamping);
    RUN_TEST(test_merge_partial_reset_and_calibrated_flag);
    return UNITY_END();
}
