#include "Gestures.h"

namespace gestures {

namespace {
float clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
}  // namespace

size_t headFrames(Gesture g, float intensity, Keyframe* out, size_t cap)
{
    const float k = clamp01(intensity);
    switch (g) {
        case Gesture::Tantrum: {
            constexpr size_t n = 7;
            if (out == nullptr || cap < n) {
                return 0;
            }
            const float shake = 8.0f + 10.0f * k;  // degrees each side
            const float up    = 20.0f + 25.0f * k;  // pitch above the start pose; 45 = the ceiling
            // "No, no, no": fast small swings around the start yaw.
            out[0] = {{+shake, 0.0f}, 1.0f, 170, 0.0f};
            out[1] = {{-shake, 0.0f}, 1.0f, 170, 0.0f};
            out[2] = {{+shake, 0.0f}, 1.0f, 170, 0.0f};
            out[3] = {{-shake, 0.0f}, 1.0f, 170, 0.0f};
            out[4] = {{0.0f, 0.0f}, 1.0f, 200, 0.0f};
            // Exasperated: look up at the ceiling, eyes rolled up, hold.
            out[5] = {{0.0f, up}, 0.7f, 1300, 1.0f};
            // A beat before coming back down (the return itself is automatic).
            out[6] = {{0.0f, up * 0.8f}, 0.4f, 250, 0.6f};
            return n;
        }
        case Gesture::Thinking: {
            constexpr size_t n = 2;
            if (out == nullptr || cap < n) {
                return 0;
            }
            // Toward the eyes of the "thinking" face: robot's left (yaw < 0) and
            // a little up. Slow, like a thought, not a reflex. The eyes keep the
            // mood's own gaze (eyes_y 0 adds nothing to it).
            const float yaw   = -(6.0f + 9.0f * k);  // 15 degrees at full intensity
            const float pitch = 2.0f + 4.0f * k;
            out[0] = {{yaw, pitch}, 0.3f, 2600, 0.0f};
            out[1] = {{yaw * 1.1f, pitch * 1.15f}, 0.15f, 1400, 0.0f};  // a slow drift while pondering
            return n;
        }
        case Gesture::Nod: {
            constexpr size_t n = 6;
            if (out == nullptr || cap < n) {
                return 0;
            }
            // "Yes": three calm dips, about two seconds (2026-12-04: the first version, two dips in
            // ~0.4 s, was too quick and too short to read as a nod).
            const float dip = 5.0f + 7.0f * k;  // degrees down
            out[0] = {{0.0f, -dip}, 0.5f, 340, 0.0f};
            out[1] = {{0.0f, dip * 0.15f}, 0.5f, 280, 0.0f};
            out[2] = {{0.0f, -dip * 0.85f}, 0.5f, 320, 0.0f};
            out[3] = {{0.0f, dip * 0.1f}, 0.5f, 280, 0.0f};
            out[4] = {{0.0f, -dip * 0.6f}, 0.5f, 300, 0.0f};
            out[5] = {{0.0f, 0.0f}, 0.45f, 260, 0.0f};
            return n;
        }
        case Gesture::Shake: {
            constexpr size_t n = 5;
            if (out == nullptr || cap < n) {
                return 0;
            }
            // "No": a calm turn to each side, twice, fading; about two seconds (the tantrum's shake
            // is faster and wider).
            const float turn = 6.0f + 8.0f * k;  // degrees each side
            out[0] = {{+turn, 0.0f}, 0.5f, 380, 0.0f};
            out[1] = {{-turn, 0.0f}, 0.5f, 420, 0.0f};
            out[2] = {{+turn * 0.8f, 0.0f}, 0.5f, 380, 0.0f};
            out[3] = {{-turn * 0.6f, 0.0f}, 0.5f, 360, 0.0f};
            out[4] = {{0.0f, 0.0f}, 0.45f, 260, 0.0f};
            return n;
        }
    }
    return 0;
}

}  // namespace gestures
