#include "BodyModel.h"

#include <cmath>

namespace body {

namespace {

constexpr float kPi  = 3.14159265358979f;
constexpr float kTau = 2.0f * kPi;

float clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
float lerp(float a, float b, float t) { return a + (b - a) * t; }

// Fraction of the remaining distance covered in dt for a first-order lag.
float easeFactor(float dt_s, float tau_s) { return 1.0f - std::exp(-dt_s / tau_s); }

// Raised-cosine bump of half-width w centred on c.
float bump(float p, float c, float w)
{
    const float d = (p - c) / w;
    return (d > -1.0f && d < 1.0f) ? 0.5f * (1.0f + std::cos(kPi * d)) : 0.0f;
}

// 0 -> 1 -> 0 over u = 0..1, smooth at both ends.
float bell(float u) { return 0.5f * (1.0f - std::cos(kTau * clamp01(u))); }
float smooth(float x)
{
    x = clamp01(x);
    return x * x * (3.0f - 2.0f * x);
}
// Attack over the first share a, hold, release over the last share r.
float ahr(float u, float a, float r)
{
    if (u < a) return smooth(u / a);
    if (u > 1.0f - r) return smooth((1.0f - u) / r);
    return 1.0f;
}

uint8_t toByte(float v)
{
    v = v < 0.0f ? 0.0f : (v > 255.0f ? 255.0f : v);
    return static_cast<uint8_t>(v + 0.5f);
}

MoodTarget mt(float sl, float sr, float el, float er, float drop, float bpm, float breaths, float depth, float glow,
              Rgb heart)
{
    MoodTarget t;
    t.arm_left_deg     = sl;
    t.arm_right_deg    = sr;
    t.elbow_left_deg   = el;
    t.elbow_right_deg  = er;
    t.shoulder_drop_px = drop;
    t.heart_bpm        = bpm;
    t.breaths_per_min  = breaths;
    t.breath_depth     = depth;
    t.glow             = glow;
    t.heart            = heart;
    return t;
}

MotionSpec ms(float osc_sh, float osc_el, float hz, bool alt, float noise, float bounce, float spring_hz, float zeta,
              float talk, Accent accent, float amin, float amax)
{
    MotionSpec s;
    s.osc_shoulder_deg = osc_sh;
    s.osc_elbow_deg    = osc_el;
    s.osc_hz           = hz;
    s.osc_alternate    = alt;
    s.noise_deg        = noise;
    s.bounce_px        = bounce;
    s.spring_hz        = spring_hz;
    s.spring_zeta      = zeta;
    s.talk_scale       = talk;
    s.accent           = accent;
    s.accent_min_s     = amin;
    s.accent_max_s     = amax;
    return s;
}

}  // namespace

MoodTarget moodTarget(Mood m)
{
    // A starting point, tuned on the unit (2026-12-11). Angles: see BodyModel.h.
    //                 shoulders  elbows      drop bpm  breaths depth glow  heart colour
    switch (m) {
        case Mood::Happy:     return mt(35, 35, 25, 25, 0, 80, 16, 0.60f, 0.80f, {255, 120, 150});  // arms open
        case Mood::Sad:       return mt(3, 3, -8, -8, 5, 52, 8, 0.35f, 0.25f, {90, 110, 200});      // hanging, hands in
        case Mood::Surprised: return mt(30, 30, 150, 150, 0, 110, 22, 0.80f, 0.90f, {255, 200, 80}); // hands up, palms out
        case Mood::Curious:   return mt(10, 42, 8, 75, 0, 70, 14, 0.50f, 0.70f, {80, 200, 220});    // one hand raised
        case Mood::Thinking:  return mt(15, 25, -110, 185, 0, 64, 10, 0.40f, 0.60f, {150, 110, 230}); // hand on chin
        case Mood::Sleepy:    return mt(2, 2, 0, 0, 0, 48, 6, 0.90f, 0.15f, {70, 70, 140});        // limp
        case Mood::Excited:   return mt(115, 115, 30, 30, 0, 125, 24, 0.70f, 1.00f, {255, 90, 40}); // arms up high
        case Mood::Angry:     return mt(35, 35, -100, -100, 0, 118, 22, 0.75f, 0.90f, {255, 30, 20}); // fists on hips
        case Mood::Neutral:
        default:              return mt(12, 12, 10, 8, 0, 60, 12, 0.50f, 0.50f, {230, 70, 90});
    }
}

MotionSpec motionSpec(Mood m)
{
    //                   rhythm sh/el/Hz  alternate noise dip  spring Hz/zeta talk  accent            every (s)
    switch (m) {
        case Mood::Happy:     return ms(6, 5, 1.2f, false, 2.0f, 3, 1.4f, 0.75f, 1.2f, Accent::Wave, 10, 20);
        case Mood::Sad:       return ms(1.5f, 1, 0.08f, true, 1.5f, 0, 0.7f, 0.95f, 0.5f, Accent::Sigh, 10, 14);
        case Mood::Surprised: return ms(1, 1, 6.0f, true, 1.0f, 0, 1.8f, 0.45f, 0.8f, Accent::None, 0, 0);
        case Mood::Curious:   return ms(4, 4, 0.25f, true, 2.0f, 0, 1.1f, 0.80f, 1.0f, Accent::SwitchSide, 6, 10);
        case Mood::Thinking:  return ms(0.5f, 0.5f, 0.2f, true, 1.0f, 0, 1.0f, 0.85f, 0.7f, Accent::ChinTap, 5, 9);
        case Mood::Sleepy:    return ms(0, 0, 0.0f, false, 0.0f, 0, 0.35f, 1.0f, 0.0f, Accent::None, 0, 0);
        case Mood::Excited:   return ms(12, 8, 2.5f, true, 2.0f, 4, 1.8f, 0.70f, 1.6f, Accent::Yay, 4, 8);
        case Mood::Angry:     return ms(1.5f, 1.5f, 8.0f, true, 1.0f, 0, 1.6f, 0.80f, 1.0f, Accent::Stomp, 5, 7);
        case Mood::Neutral:
        default:              return ms(3, 2, 0.15f, true, 2.0f, 0, 1.2f, 0.85f, 1.0f, Accent::WeightShift, 8, 15);
    }
}

MoodTarget blend(const MoodTarget& a, const MoodTarget& b, float t)
{
    t = clamp01(t);
    MoodTarget out;
    out.arm_left_deg     = lerp(a.arm_left_deg, b.arm_left_deg, t);
    out.arm_right_deg    = lerp(a.arm_right_deg, b.arm_right_deg, t);
    out.elbow_left_deg   = lerp(a.elbow_left_deg, b.elbow_left_deg, t);
    out.elbow_right_deg  = lerp(a.elbow_right_deg, b.elbow_right_deg, t);
    out.shoulder_drop_px = lerp(a.shoulder_drop_px, b.shoulder_drop_px, t);
    out.heart_bpm        = lerp(a.heart_bpm, b.heart_bpm, t);
    out.breaths_per_min  = lerp(a.breaths_per_min, b.breaths_per_min, t);
    out.breath_depth     = lerp(a.breath_depth, b.breath_depth, t);
    out.glow             = lerp(a.glow, b.glow, t);
    out.heart.r = toByte(lerp(a.heart.r, b.heart.r, t));
    out.heart.g = toByte(lerp(a.heart.g, b.heart.g, t));
    out.heart.b = toByte(lerp(a.heart.b, b.heart.b, t));
    return out;
}

namespace {

MotionSpec blendSpec(const MotionSpec& a, const MotionSpec& b, float t)
{
    t = clamp01(t);
    MotionSpec out     = b;  // the mood's accent and rhythm pattern
    out.osc_shoulder_deg = lerp(a.osc_shoulder_deg, b.osc_shoulder_deg, t);
    out.osc_elbow_deg    = lerp(a.osc_elbow_deg, b.osc_elbow_deg, t);
    out.osc_hz           = lerp(a.osc_hz, b.osc_hz, t);
    out.noise_deg        = lerp(a.noise_deg, b.noise_deg, t);
    out.bounce_px        = lerp(a.bounce_px, b.bounce_px, t);
    out.spring_hz        = lerp(a.spring_hz, b.spring_hz, t);
    out.spring_zeta      = lerp(a.spring_zeta, b.spring_zeta, t);
    out.talk_scale       = lerp(a.talk_scale, b.talk_scale, t);
    return out;
}

}  // namespace

float beatPulse(float phase)
{
    phase -= std::floor(phase);
    // Wrap the "lub" around 0 so the pulse is continuous at the beat boundary.
    const float lub = bump(phase, 0.0f, 0.07f) + bump(phase, 1.0f, 0.07f);
    const float dub = 0.55f * bump(phase, 0.2f, 0.06f);
    return clamp01(lub + dub);
}

BodyModel::BodyModel()
{
    for (float& p : _noise_ph) p = kTau * rand01();
    setMood(Mood::Neutral, 0.7f);
    // Start at rest on the target, not easing in from zero.
    _joint[0].x = _target.arm_left_deg;
    _joint[1].x = _target.arm_right_deg;
    _joint[2].x = _target.elbow_left_deg;
    _joint[3].x = _target.elbow_right_deg;
    _pose.arm_left_deg    = _target.arm_left_deg;
    _pose.arm_right_deg   = _target.arm_right_deg;
    _pose.elbow_left_deg  = _target.elbow_left_deg;
    _pose.elbow_right_deg = _target.elbow_right_deg;
    _pose.heart_bpm       = _target.heart_bpm;
    _pose.glow            = _target.glow;
    _pose.heart           = _target.heart;
    _heart_r = _target.heart.r;
    _heart_g = _target.heart.g;
    _heart_b = _target.heart.b;
    _breaths_per_min = _target.breaths_per_min;
    _breath_depth    = _target.breath_depth;
}

float BodyModel::rand01()
{
    _rng ^= _rng << 13;
    _rng ^= _rng >> 17;
    _rng ^= _rng << 5;
    return static_cast<float>(_rng >> 8) / 16777216.0f;
}

void BodyModel::setMood(Mood m, float intensity)
{
    if (std::isnan(intensity)) {
        intensity = 0.7f;
    }
    const Mood prev = _mood;
    _mood      = m;
    _intensity = clamp01(intensity);
    _target    = blend(moodTarget(Mood::Neutral), moodTarget(m), _intensity);
    _spec      = blendSpec(motionSpec(Mood::Neutral), motionSpec(m), _intensity);
    if (m == prev) {
        return;
    }
    _mirror      = false;
    _accent_turn = 0;
    scheduleAccent();
    // Waking up: a stretch, both arms up, then a shake-out (2026-12-11).
    if (prev == Mood::Sleepy && _still > 0.3f) {
        start(_stretch, Shot::Stretch, 2.2f, 2, 1.0f);
    }
    // A surprise or excitement starts with a little dip the other way and a hop.
    if (_lively && (m == Mood::Surprised || m == Mood::Excited)) {
        start(_entry, Shot::Entry, 0.5f, 2, _intensity);
    }
}

void BodyModel::huff(uint32_t now_ms, float intensity)
{
    _huff_active    = true;
    _huff_start_ms  = now_ms;
    _huff_intensity = std::isnan(intensity) ? 1.0f : clamp01(intensity);
}

void BodyModel::gesture(Gesture g, float intensity)
{
    const float k = std::isnan(intensity) ? 1.0f : clamp01(intensity);
    switch (g) {
        case Gesture::Nod:    start(_gesture, Shot::Nod, 0.9f, 2, k); break;
        case Gesture::Shake:  start(_gesture, Shot::Shake, 1.0f, 2, k); break;
        case Gesture::Tilt:   start(_gesture, Shot::Tilt, 1.2f, _mirror ? 0 : 1, k); break;
        case Gesture::Recoil: start(_gesture, Shot::Recoil, 0.8f, 2, k); break;
        case Gesture::LeanIn: start(_gesture, Shot::LeanIn, 2.5f, 2, k); break;
    }
}

void BodyModel::speechPhrase()
{
    // Not every phrase, never while asleep, during a gesture or a tantrum.
    const float scale = _spec.talk_scale * (1.0f - _still);
    if (scale < 0.05f || _huff_active || _gesture.active(_t) || _talk.active(_t)) {
        return;
    }
    if (rand01() >= 0.6f) {
        return;
    }
    const int side = rand01() < 0.2f ? 2 : _talk_side;
    _talk_side ^= 1;
    start(_talk, Shot::Talk, 0.6f, side, 15.0f * scale * (0.7f + 0.6f * rand01()));
}

bool BodyModel::stretching() const { return _stretch.active(_t); }

void BodyModel::start(Play& p, Shot kind, float dur_s, int side, float k)
{
    p.kind    = kind;
    p.start_s = _t;
    p.dur_s   = dur_s;
    p.side    = side;
    p.k       = k;
}

void BodyModel::scheduleAccent()
{
    _accent_due = _spec.accent == Accent::None ? -1.0f : _t + randRange(_spec.accent_min_s, _spec.accent_max_s);
}

void BodyModel::fireAccent()
{
    const float k = 0.5f + 0.5f * _intensity;
    Accent a      = _spec.accent;
    // Some moods vary their accent: now and then a "yay" instead of a wave, the hands swapped while thinking.
    if (a == Accent::Wave && _accent_turn % 3 == 2) a = Accent::Yay;
    if (a == Accent::ChinTap && _accent_turn % 3 == 2) a = Accent::SwitchSide;
    const int side = _accent_turn & 1;
    switch (a) {
        case Accent::WeightShift: start(_accent, Shot::WeightShift, 1.6f, side, k); break;
        case Accent::Wave:        start(_accent, Shot::Wave, 2.4f, side, k); break;
        case Accent::Sigh:        start(_accent, Shot::Sigh, 3.0f, 2, k); break;
        case Accent::ChinTap:     start(_accent, Shot::ChinTap, 1.5f, _mirror ? 0 : 1, k); break;
        case Accent::SwitchSide:  _mirror = !_mirror; break;
        case Accent::Yay:         start(_accent, Shot::Yay, 1.0f, 2, k); break;
        case Accent::Stomp:
            if (_intensity < 0.7f) {  // only when really angry
                ++_accent_turn;
                scheduleAccent();
                return;
            }
            start(_accent, Shot::Stomp, 0.5f, 2, k);
            break;
        case Accent::None: break;
    }
    _last_accent = a;
    ++_accent_count;
    ++_accent_turn;
    scheduleAccent();
}

void BodyModel::addPlay(const Play& p, Offsets& o) const
{
    if (!p.active(_t)) {
        return;
    }
    const float t = _t - p.start_s;
    const float u = clamp01(t / p.dur_s);
    const float k = p.k;
    for (int s = 0; s < 2; ++s) {
        if (p.side != 2 && p.side != s) continue;
        const float sh = _joint[s].x, el = _joint[2 + s].x;  // where the spring has the joint now
        float e = 0.0f;
        switch (p.kind) {
            case Shot::WeightShift: o.sh[s] += 6.0f * k * bell(u); break;
            case Shot::Wave:
                e = ahr(u, 0.2f, 0.25f) * k;
                o.sh[s] += (110.0f - sh) * e;
                o.el[s] += (20.0f - el) * e + 25.0f * std::sin(kTau * 2.5f * t) * e;
                break;
            case Shot::Sigh:  // rise, then sink lower than before
                o.sh[s] += 4.0f * k * std::sin(kTau * u);
                break;
            case Shot::ChinTap:  // three taps
                o.el[s] -= 3.0f * k * std::fmax(0.0f, std::sin(kTau * 2.0f * t));
                break;
            case Shot::Yay:
                e = bell(u) * k;
                o.sh[s] += (150.0f - sh) * e;
                o.el[s] += (10.0f - el) * e;
                break;
            case Shot::Stomp: o.sh[s] += 10.0f * k * ahr(u, 0.12f, 0.6f); break;
            case Shot::Nod: o.el[s] -= 8.0f * k * 0.5f * (1.0f - std::cos(2.0f * kTau * u)); break;  // two dips
            case Shot::Shake:  // palms out, side to side twice
                e = ahr(u, 0.2f, 0.25f) * k;
                o.el[s] += (35.0f + (s == 0 ? 10.0f : -10.0f) * std::sin(2.0f * kTau * u)) * e;
                break;
            case Shot::Tilt:
                e = ahr(u, 0.25f, 0.3f) * k;
                o.sh[s] += 30.0f * e;
                o.el[s] += 60.0f * e;
                break;
            case Shot::Recoil:  // a jerk up toward the chest, then settle
                e = ahr(u, 0.12f, 0.6f) * k;
                o.sh[s] += 25.0f * e;
                o.el[s] += 70.0f * e;
                break;
            case Shot::LeanIn:  // the forearms together in front, held
                e = ahr(u, 0.16f, 0.2f) * k;
                o.sh[s] += 10.0f * e;
                o.el[s] -= 60.0f * e;
                break;
            case Shot::Talk:
                e = bell(u);
                o.el[s] += k * e;
                o.sh[s] += k / 3.0f * e;
                break;
            case Shot::Stretch:
                if (u < 0.7f) {
                    e = ahr(u / 0.7f, 0.35f, 0.3f);
                    o.sh[s] += (150.0f - sh) * e;
                    o.el[s] += (0.0f - el) * e;
                } else {
                    o.el[s] += 6.0f * std::sin(kTau * 6.0f * t) * ((1.0f - u) / 0.3f);  // shake out
                }
                break;
            case Shot::Entry:  // anticipation: a quick dip before the spring snaps up
                if (t < 0.15f) o.sh[s] -= 5.0f * k * std::sin(kPi * t / 0.15f);
                break;
            case Shot::None: break;
        }
    }
    // The whole upper body (dips: the head stays where it is, the knees bend).
    switch (p.kind) {
        case Shot::Sigh: o.breath += 0.3f * k * std::sin(kPi * clamp01(2.0f * u)); break;
        case Shot::Yay: o.dy += 6.0f * k * std::sin(kPi * u); break;
        case Shot::Stomp: o.dy += 3.0f * k * bell(u); break;
        case Shot::Recoil: o.dy += 3.0f * k * bell(u); break;
        case Shot::Entry:
            if (t > 0.1f) o.dy += 7.0f * k * std::sin(kPi * clamp01((t - 0.1f) / 0.4f));
            break;
        default: break;
    }
}

void BodyModel::update(uint32_t now_ms)
{
    if (!_started) {
        _started = true;
        _last_ms = now_ms;
        return;
    }
    float dt = static_cast<float>(now_ms - _last_ms) / 1000.0f;  // unsigned: wrap-safe
    _last_ms = now_ms;
    if (dt <= 0.0f) {
        return;
    }
    if (dt > kMaxStepS) {
        dt = kMaxStepS;
    }
    _t += dt;

    if (_huff_active && now_ms - _huff_start_ms >= kHuffMs) {
        _huff_active = false;
    }

    // Sleepy: the body holds still (the user, 2026-12-05); the heart only glows, dimly.
    const float still_target = (_mood == Mood::Sleepy && !_huff_active) ? _intensity : 0.0f;
    _still = lerp(_still, still_target, easeFactor(dt, kStillEaseTauS));
    const float move = 1.0f - _still;

    // The joints: springs toward the mood's pose (mirrored: the raised hand on the other side).
    float tg[4] = {_target.arm_left_deg, _target.arm_right_deg, _target.elbow_left_deg, _target.elbow_right_deg};
    if (_mirror) {
        float x = tg[0]; tg[0] = tg[1]; tg[1] = x;
        x = tg[2]; tg[2] = tg[3]; tg[3] = x;
    }
    float w = kTau * _spec.spring_hz, z = _spec.spring_zeta;
    MoodTarget rhythm = _target;
    if (_huff_active) {
        // Arms up (90..115 degrees), a racing red heart; fast in, eased out.
        tg[0] = tg[1] = 90.0f + 25.0f * _huff_intensity;
        tg[2] = tg[3] = 20.0f;
        w = kTau * 2.2f;
        z = 0.6f;
        rhythm.heart_bpm = 150.0f;
        rhythm.glow      = 1.0f;
        rhythm.heart     = {255, 0, 0};
    }
    const int steps = static_cast<int>(std::ceil(dt / 0.01f));
    const float h   = dt / static_cast<float>(steps);
    for (int i = 0; i < steps; ++i) {
        for (int j = 0; j < 4; ++j) {
            Spring& s     = _joint[j];
            const float a = w * w * (tg[j] - s.x) - 2.0f * z * w * s.v;
            s.v += a * h;
            s.x += s.v * h;
        }
    }
    _drop = lerp(_drop, _target.shoulder_drop_px, easeFactor(dt, 0.5f));

    const float rhythm_k = easeFactor(dt, _huff_active ? 0.07f : kRhythmEaseTauS);
    _pose.heart_bpm   = lerp(_pose.heart_bpm, rhythm.heart_bpm, rhythm_k);
    _pose.glow        = lerp(_pose.glow, rhythm.glow, rhythm_k);
    _breaths_per_min  = lerp(_breaths_per_min, _target.breaths_per_min, rhythm_k);
    _breath_depth     = lerp(_breath_depth, _target.breath_depth, rhythm_k);
    _heart_r = lerp(_heart_r, rhythm.heart.r, rhythm_k);
    _heart_g = lerp(_heart_g, rhythm.heart.g, rhythm_k);
    _heart_b = lerp(_heart_b, rhythm.heart.b, rhythm_k);
    _pose.heart = {toByte(_heart_r), toByte(_heart_g), toByte(_heart_b)};

    _beat_phase += dt * _pose.heart_bpm / 60.0f;
    while (_beat_phase >= 1.0f) {
        _beat_phase -= 1.0f;
        ++_beats;
    }
    _breath_phase += dt * _breaths_per_min / 60.0f;
    _breath_phase -= std::floor(_breath_phase);
    _osc_phase += dt * _spec.osc_hz;
    _osc_phase -= std::floor(_osc_phase);

    _pose.heart_scale = 1.0f + kBeatAmplitude * move * beatPulse(_beat_phase);
    float breath      = move * _breath_depth * 0.5f * (1.0f - std::cos(kTau * _breath_phase));

    // The motion on top of the springs.
    Offsets o;
    if (!_huff_active) {
        if (_lively && move > 0.001f) {
            for (int s = 0; s < 2; ++s) {
                const float ph = kTau * (_osc_phase + (_spec.osc_alternate && s == 1 ? 0.5f : 0.0f));
                // Fast rhythms (a tremor, a tremble) are made irregular by a second sine.
                const float osc = _spec.osc_hz > 5.0f ? 0.7f * std::sin(ph) + 0.3f * std::sin(1.37f * ph + 1.0f)
                                                      : std::sin(ph);
                o.sh[s] += move * (_spec.osc_shoulder_deg * osc + kBreathLiftDeg * breath);
                o.el[s] += move * _spec.osc_elbow_deg * std::sin(ph - 0.6f);  // the forearm follows
            }
            for (int j = 0; j < 4; ++j) {
                const float f1 = 0.06f + 0.011f * j, f2 = 0.13f + 0.017f * j;
                const float n  = 0.6f * std::sin(kTau * f1 * _t + _noise_ph[j]) +
                                 0.4f * std::sin(kTau * f2 * _t + _noise_ph[4 + j]);
                (j < 2 ? o.sh[j] : o.el[j - 2]) += move * _spec.noise_deg * n;
            }
            const float cycles = _spec.osc_alternate ? 2.0f : 1.0f;  // a dip per pump
            o.dy += move * _spec.bounce_px * 0.5f * (1.0f - std::cos(kTau * cycles * _osc_phase));
            if (_accent_due >= 0.0f && _t >= _accent_due) {
                if (move > 0.5f && !_gesture.active(_t) && !_accent.active(_t)) {
                    fireAccent();
                } else {
                    _accent_due = _t + 1.0f;
                }
            }
            Offsets a;
            addPlay(_accent, a);
            for (int s = 0; s < 2; ++s) {
                o.sh[s] += move * a.sh[s];
                o.el[s] += move * a.el[s];
            }
            o.dy += move * a.dy;
            o.breath += move * a.breath;
        }
        addPlay(_gesture, o);
        addPlay(_talk, o);
        addPlay(_stretch, o);
        addPlay(_entry, o);
    }

    _pose.arm_left_deg     = clampf(_joint[0].x + o.sh[0], -30.0f, 175.0f);
    _pose.arm_right_deg    = clampf(_joint[1].x + o.sh[1], -30.0f, 175.0f);
    _pose.elbow_left_deg   = clampf(_joint[2].x + o.el[0], -160.0f, 210.0f);
    _pose.elbow_right_deg  = clampf(_joint[3].x + o.el[1], -160.0f, 210.0f);
    _pose.shoulder_drop_px = _drop;
    _pose.body_dy_px       = clampf(o.dy, 0.0f, kMaxDipPx);
    _pose.breath           = clamp01(breath + o.breath);
}

}  // namespace body
