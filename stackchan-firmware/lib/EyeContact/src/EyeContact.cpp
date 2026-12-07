#include "EyeContact.h"

#include <algorithm>
#include <cmath>

namespace eyecontact {

namespace {
constexpr float kPi = 3.14159265f;
float deg(float rad) { return rad * 180.0f / kPi; }
float rad(float d) { return d * kPi / 180.0f; }
float clampAbs(float v, float lim) { return std::max(-lim, std::min(lim, v)); }
}  // namespace

void EyeContact::setEnabled(bool on)
{
    _enabled = on;
    if (!on) _have_face = false;
}

void EyeContact::face(const Face& f, uint32_t now_ms)
{
    if (!_enabled || !(f.score >= _cfg.min_score) || std::fabs(f.x) > 1.0f || std::fabs(f.y) > 1.0f) {
        return;
    }
    // A pinhole camera: the angle off the axis grows with atan, not linearly.
    const float ax = deg(std::atan(f.x * std::tan(rad(_cfg.hfov_deg * 0.5f))));
    const float ay = deg(std::atan(f.y * std::tan(rad(_cfg.vfov_deg * 0.5f))));
    _face_yaw   = f.yaw_deg + _cfg.x_sign * ax;
    _face_pitch = f.pitch_deg - ay;  // image down = pitch down
    _face_at    = now_ms;
    _have_face  = true;
}

void EyeContact::none(uint32_t now_ms)
{
    (void)now_ms;
    _have_face = false;
}

void EyeContact::smoothTo(float yaw, float pitch, float dt_s)
{
    const float k = _cfg.tau_s > 0.0f ? 1.0f - std::exp(-std::max(0.0f, dt_s) / _cfg.tau_s) : 1.0f;
    _out.yaw_deg += (yaw - _out.yaw_deg) * k;
    _out.pitch_deg += (pitch - _out.pitch_deg) * k;
    if (std::fabs(_out.yaw_deg) < 0.05f && yaw == 0.0f) _out.yaw_deg = 0.0f;
    if (std::fabs(_out.pitch_deg) < 0.05f && pitch == 0.0f) _out.pitch_deg = 0.0f;
}

const Correction& EyeContact::update(float radar_yaw_deg, float radar_pitch_deg, uint32_t now_ms, float dt_s)
{
    const bool fresh = _enabled && _have_face && now_ms - _face_at <= _cfg.hold_ms;
    float want_yaw = 0.0f, want_pitch = 0.0f;
    _out.active = false;
    if (fresh) {
        const float ey = _face_yaw - radar_yaw_deg;
        const float ep = _face_pitch - radar_pitch_deg;
        if (std::fabs(ey) <= _cfg.gate_deg && std::fabs(ep) <= _cfg.gate_pitch_deg) {
            want_yaw    = clampAbs(ey, _cfg.max_corr_deg);
            want_pitch  = clampAbs(ep, _cfg.max_corr_pitch_deg);
            _out.active = true;
        }
    }
    // Dead zone: small changes of what is wanted are not followed (the face box jitters by a pixel or two).
    if (!_out.active || std::fabs(want_yaw - _want_yaw) >= _cfg.dead_deg) _want_yaw = want_yaw;
    if (!_out.active || std::fabs(want_pitch - _want_pitch) >= _cfg.dead_deg) _want_pitch = want_pitch;
    smoothTo(_want_yaw, _want_pitch, dt_s);
    return _out;
}

const Correction& EyeContact::idle(float dt_s)
{
    _out.active = false;
    _want_yaw = _want_pitch = 0.0f;
    smoothTo(0.0f, 0.0f, dt_s);
    return _out;
}

void EyeContact::reset()
{
    _have_face = false;
    _want_yaw = _want_pitch = 0.0f;
    _out = Correction{};
}

}  // namespace eyecontact
