#include "RadarCalibration.h"

#include <cmath>

namespace {
int16_t clamp16(float v)
{
    if (v > 32767.0f) return 32767;
    if (v < -32768.0f) return -32768;
    return static_cast<int16_t>(std::lround(v));
}
}  // namespace

void RadarCalibration::apply(int16_t x_mm, int16_t y_mm, int16_t& bx_mm, int16_t& by_mm) const
{
    const float a  = aim_deg * 3.14159265f / 180.0f;
    const float c  = std::cos(a);
    const float s  = std::sin(a);
    const float sx = static_cast<float>(x_sign) * static_cast<float>(x_mm);
    const float sy = static_cast<float>(y_mm);
    bx_mm          = clamp16(sx * c - sy * s + static_cast<float>(offset_x_mm));
    by_mm          = clamp16(sx * s + sy * c + static_cast<float>(offset_y_mm));
}

void RadarCalibration::merge(const proto::RadarCalUpdate& u, const RadarCalibration& defaults)
{
    if (u.reset) *this = defaults;
    if (u.has_x_sign) x_sign = u.x_sign;
    if (u.has_aim_deg) aim_deg = u.aim_deg;
    if (u.has_offset_x) offset_x_mm = u.offset_x_mm;
    if (u.has_offset_y) offset_y_mm = u.offset_y_mm;
    if (u.has_height) height_mm = u.height_mm;
    // A reset alone goes back to "not calibrated"; any value makes it calibrated.
    calibrated = u.has_x_sign || u.has_aim_deg || u.has_offset_x || u.has_offset_y || u.has_height
                     ? true
                     : (u.reset ? false : calibrated);
}

proto::RadarCalReport RadarCalibration::report() const
{
    proto::RadarCalReport r;
    r.present     = true;
    r.calibrated  = calibrated;
    r.x_sign      = x_sign;
    r.aim_deg     = aim_deg;
    r.offset_x_mm = offset_x_mm;
    r.offset_y_mm = offset_y_mm;
    r.height_mm   = height_mm;
    return r;
}
