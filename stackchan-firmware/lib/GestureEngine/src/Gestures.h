// Gestures: expressive head movements as keyframes for MotionController.
//
// Milestone 7 in the plan, started with one gesture on 2026-09-25:
//   tantrum  a few quick "no, no, no" shakes, then an exasperated look up at
//            the ceiling with the eyes rolled up, then back. The only time the
//            head goes past the everyday pitch limit (MotionConfig::gesture_limits).
//   thinking the head turns about 15 degrees toward where the thinking eyes look
//            (up and to the robot's left), lingers, then comes back.
//   nod      "yes": three calm dips of the head, ~2 s (2026-12-04, emotion tags from Claude).
//   shake    "no": a calm turn to each side, twice, ~2 s; gentler than the tantrum's.
// Intensity (0..1) scales the size of the movements. Pure C++ (native tests).
#pragma once

#include <cstddef>

#include "MotionTypes.h"

namespace gestures {

enum class Gesture : unsigned char { Tantrum, Thinking, Nod, Shake };  // same order as proto::Gesture

constexpr size_t kMaxFrames = 12;

// Writes the head keyframes into `out` and returns how many (0 if cap is too small).
size_t headFrames(Gesture g, float intensity, Keyframe* out, size_t cap);

}  // namespace gestures
