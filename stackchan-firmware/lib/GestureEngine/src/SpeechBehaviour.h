// SpeechBehaviour: how the head moves while the robot speaks (M5 slice E, 2026-12-04).
//
// People who talk do not bob all the time: they move a little at the ends of phrases, blink there
// more than in the middle of a phrase, and look at whom they talk to. The Pi sends `speech`
// start / phrase / stop, timed to the body's playback; this decides, per new phrase, whether the
// head makes a small beat (a slight dip or a slight turn, a few degrees, at most every
// kMinBeatGapMs) and whether the eyes blink. The first phrase may instead look aside a moment (people
// look away as they start to say something, then back: M7, 2026-12-07). Pure C++ (native tests).
#pragma once

#include <cstddef>
#include <cstdint>

#include "MotionTypes.h"

namespace gestures {

class SpeechBehaviour {
public:
    static constexpr uint32_t kMinBeatGapMs  = 2500;   // beats stay rare: no constant bobbing
    static constexpr uint32_t kTimeoutMs     = 20000;  // no stop and no phrase this long: not speaking
    static constexpr uint8_t kBeatPercent    = 55;     // a new phrase gets a beat this often
    static constexpr uint8_t kBlinkPercent   = 60;     // ... and a blink this often
    static constexpr uint8_t kLookAwayPercent = 45;    // the first phrase of a turn: a look aside this often
    static constexpr float kTalkingBlinkRate = 0.6f;   // fewer blinks in the middle of a phrase

    struct Action {
        bool beat  = false;
        bool blink = false;
        bool look_away = false;  // the first phrase: look aside as the thought forms (no beat then)
    };

    explicit SpeechBehaviour(uint32_t seed = 0x5EEC4u) : _rng(seed ? seed : 1u) {}

    void start(uint32_t now_ms);
    Action phrase(uint32_t now_ms);  // a new sentence starts playing
    void stop(uint32_t now_ms);
    bool speaking(uint32_t now_ms) const;
    // The head keyframes of a beat (a small dip or a small turn, alternating at random): how many.
    size_t beatFrames(Keyframe* out, size_t cap);

private:
    uint32_t next();
    uint32_t _rng;
    bool _speaking      = false;
    uint32_t _last_ms   = 0;
    uint32_t _beat_ms   = 0;
    bool _beat_yet      = false;
    bool _first         = false;  // the next phrase is the first of this turn
};

}  // namespace gestures
