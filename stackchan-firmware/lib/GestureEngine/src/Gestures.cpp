#include "Gestures.h"

namespace gestures {

namespace {
float clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
}  // namespace

size_t headFrames(Gesture g, float intensity, Keyframe* out, size_t cap, int side)
{
    const float k = clamp01(intensity);
    const float s = side < 0 ? -1.0f : 1.0f;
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
        case Gesture::Tilt: {
            constexpr size_t n = 3;
            if (out == nullptr || cap < n) {
                return 0;
            }
            // "Hm?": no roll axis on this head, so the curious cock of the head is a slow small turn to
            // one side and a little up, held while wondering, then a slow way back.
            const float yaw   = s * (6.0f + 6.0f * k);  // 12 degrees at full intensity
            const float pitch = 3.0f + 4.0f * k;
            out[0] = {{yaw, pitch}, 0.3f, 700, 0.1f, 0.0f};
            out[1] = {{yaw * 1.05f, pitch * 1.1f}, 0.1f, 1100, 0.1f, 0.0f};  // held, a slight drift
            out[2] = {{0.0f, 0.0f}, 0.25f, 600, 0.0f};
            return n;
        }
        case Gesture::Recoil: {
            constexpr size_t n = 3;
            if (out == nullptr || cap < n) {
                return 0;
            }
            // Startled: a quick pull back (up and away from the person), a moment frozen, then a calm
            // return. The surprised face's wide eyes come with the emotion; the eyes look a little up.
            const float back = 6.0f + 8.0f * k;  // 14 degrees at full intensity
            out[0] = {{0.0f, back}, 1.0f, 220, 0.3f};
            out[1] = {{0.0f, back * 0.9f}, 0.2f, 500, 0.2f};
            out[2] = {{0.0f, 0.0f}, 0.3f, 600, 0.0f};
            return n;
        }
        case Gesture::LeanIn: {
            constexpr size_t n = 3;
            if (out == nullptr || cap < n) {
                return 0;
            }
            // Interest or sympathy: a slow dip toward the person, held, slowly back up.
            const float dip = 4.0f + 6.0f * k;  // 10 degrees at full intensity
            out[0] = {{0.0f, -dip}, 0.2f, 1000, 0.0f};
            out[1] = {{0.0f, -dip * 1.1f}, 0.08f, 1400, 0.0f};
            out[2] = {{0.0f, 0.0f}, 0.2f, 800, 0.0f};
            return n;
        }
        case Gesture::LookAway: {
            constexpr size_t n = 3;
            if (out == nullptr || cap < n) {
                return 0;
            }
            // A thought forming: the head turns aside and a little up (the eyes lead it, updateGaze),
            // stays a moment, then comes back to the person.
            const float yaw   = s * (8.0f + 8.0f * k);  // 16 degrees at full intensity
            const float pitch = 2.0f + 3.0f * k;
            out[0] = {{yaw, pitch}, 0.4f, 600, 0.15f, s * 0.5f};  // the eyes go first
            out[1] = {{yaw, pitch}, 0.1f, 700, 0.15f, s * 0.3f};
            out[2] = {{0.0f, 0.0f}, 0.4f, 450, 0.0f};
            return n;
        }
    }
    return 0;
}

}  // namespace gestures
