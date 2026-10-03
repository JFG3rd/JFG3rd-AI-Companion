// FaceParams: everything FaceEngine needs to draw one frame, as numbers.
//
// Produced by ExpressionMixer (emotion + gaze, eased) and BlinkEngine (lid
// closure); consumed by FaceEngine. Pure data, no rendering, so the face logic
// is host-tested (pio test -e native -f test_face).
#pragma once

#include <cstdint>

namespace face {

// Same order and names as proto::Emotion (checked in App.cpp).
enum class Mood : uint8_t { Neutral, Happy, Sad, Surprised, Curious, Thinking, Sleepy, Excited, Angry };
constexpr int kMoodCount = 9;

struct EyeParams {
    float open     = 1.0f;  // eye height scale: 0 = shut .. 1 = normal .. ~1.3 = wide (surprise)
    float lid_tilt = 0.0f;  // -1 = sad (outer corner drops) .. +1 = angry/focused (inner corner drops)
    float squint   = 0.0f;  // 0 .. 1: the lower lid rises; near 1 the eye is a happy "^" arc
    float pupil    = 1.0f;  // pupil size scale: ~0.7 (surprised) .. ~1.3 (interested)
    float brow_raise = 0.0f;  // -1 = lowered .. 0 = rest .. +1 = raised high (surprise)
    float brow_tilt  = 0.0f;  // +1 = angry (inner end down) .. -1 = sad/worried (inner end up)
    float closure    = 0.0f;  // this eye's blink: 0 = open .. 1 = shut (BlinkEngine, per eye)
};

struct FaceParams {
    EyeParams left;         // the eye on the screen's left (the robot's right)
    EyeParams right;
    float gaze_x      = 0.0f;  // -1 = robot's left .. +1 = robot's right (pupils move)
    float gaze_y      = 0.0f;  // -1 = down .. +1 = up
    float mouth_smile = 0.0f;  // -1 = frown .. +1 = smile
    float mouth_open  = 0.0f;  // 0 = closed .. 1 = wide open
    float mouth_width = 1.0f;  // scale: ~0.6 (small, thinking) .. ~1.2
};

}  // namespace face
