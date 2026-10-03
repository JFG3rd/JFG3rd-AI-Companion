// IdleBehaviour: the face's own rhythm when nobody interacts with the robot.
//
// awake -> drowsy (no interaction for drowsy_after_ms) -> asleep (asleep_after_ms)
// and, on any interaction while drowsy or asleep, waking (a short wake-up),
// then awake again. Drowsy blends the sleepy look in, a little more each
// minute; asleep the lids are nearly shut and "breathe" slowly; waking asks for
// a blink and a brief surprised look. Pure C++, host-tested. It only ever
// changes the face (the App maps it onto ExpressionMixer and the blinks), never
// the head: idle behaviour must not move servos.
#pragma once

#include <cstdint>

namespace face {

enum class IdleState : uint8_t { Awake, Drowsy, Asleep, Waking };
const char* toString(IdleState s);

struct IdleConfig {
    uint32_t drowsy_after_ms = 5u * 60u * 1000u;   // no interaction for 5 min
    uint32_t asleep_after_ms = 15u * 60u * 1000u;  // 15 min
    uint32_t drowsy_ramp_ms  = 60u * 1000u;        // how long drowsiness takes to set in fully
    uint32_t waking_ms       = 1200;               // the wake-up look
    uint32_t breath_ms       = 4500;               // a sleeping breath (lids)
};

class IdleBehaviour {
public:
    explicit IdleBehaviour(const IdleConfig& cfg = IdleConfig{}) : _cfg(cfg) {}

    // Someone interacted: a message, a tap, a person seen. Wakes the face up.
    void interact(uint32_t now_ms);
    // Fall asleep now (a button on the head's page, to see it without waiting).
    void sleepNow(uint32_t now_ms);
    void update(uint32_t now_ms);

    IdleState state() const { return _state; }
    // 0 = awake .. 1 = asleep: how sleepy the face should look.
    float sleepiness() const { return _sleepiness; }
    // Extra lid closure while asleep (a slow breath), 0 otherwise.
    float sleepClosure() const { return _closure; }
    // True once, at the start of a wake-up: blink and look surprised.
    bool takeWakeUp()
    {
        const bool w = _wake_pending;
        _wake_pending = false;
        return w;
    }
    // True once, when the wake-up has finished: restore the previous mood.
    bool takeAwake()
    {
        const bool a = _awake_pending;
        _awake_pending = false;
        return a;
    }

private:
    void setState(IdleState s, uint32_t now_ms);

    IdleConfig _cfg;
    IdleState _state      = IdleState::Awake;
    uint32_t _last_ms     = 0;   // last interaction
    uint32_t _state_ms    = 0;   // entered the current state
    bool _started         = false;
    float _sleepiness     = 0.0f;
    float _closure        = 0.0f;
    bool _wake_pending    = false;
    bool _awake_pending   = false;
};

}  // namespace face
