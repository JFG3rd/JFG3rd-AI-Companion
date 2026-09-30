// RadarCalibration: where the LD2450 sits relative to the head, and the step
// from sensor coordinates to body coordinates (+x = the robot's right, +y =
// ahead, origin under the head's yaw axis). Pure C++, host-tested.
//
//   body = R(aim) * (x_sign * x, y) + (offset_x, offset_y)
//
// aim_deg > 0 means the radar is turned toward the robot's left, so a person
// straight ahead of the robot shows up to the radar's right. The Pi measures
// the values with the guided routine and sends them as radar_cal; the head
// saves them and applies them to every target it reports or tracks.
#pragma once

#include <cstdint>

#include "Protocol.h"

struct RadarCalibration {
    bool calibrated     = false;  // a radar_cal was saved (otherwise the build defaults)
    int8_t x_sign       = 1;
    float aim_deg       = 0.0f;
    int16_t offset_x_mm = 0;
    int16_t offset_y_mm = 0;
    int16_t height_mm   = 0;  // radar below the head's eyes; for pitch in Milestone 2

    // Sensor -> body. Results are clamped to int16.
    void apply(int16_t x_mm, int16_t y_mm, int16_t& bx_mm, int16_t& by_mm) const;

    // Apply a radar_cal update on top of this one (reset starts from `defaults`).
    void merge(const proto::RadarCalUpdate& u, const RadarCalibration& defaults);

    proto::RadarCalReport report() const;
};
