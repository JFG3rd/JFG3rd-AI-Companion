#include "IdleBehaviour.h"

#include <cmath>

namespace face {

const char* toString(IdleState s)
{
    switch (s) {
        case IdleState::Awake:  return "awake";
        case IdleState::Drowsy: return "drowsy";
        case IdleState::Asleep: return "asleep";
        case IdleState::Waking: return "waking";
    }
    return "awake";
}

void IdleBehaviour::setState(IdleState s, uint32_t now_ms)
{
    _state    = s;
    _state_ms = now_ms;
}

void IdleBehaviour::interact(uint32_t now_ms)
{
    _started = true;
    _last_ms = now_ms;
    if (_state == IdleState::Drowsy || _state == IdleState::Asleep) {
        setState(IdleState::Waking, now_ms);
        _wake_pending = true;
    }
}

void IdleBehaviour::sleepNow(uint32_t now_ms)
{
    _started = true;
    _last_ms = now_ms - _cfg.asleep_after_ms;  // as if nobody had been here for long
    setState(IdleState::Asleep, now_ms);
}

void IdleBehaviour::update(uint32_t now_ms)
{
    if (!_started) {
        _started  = true;
        _last_ms  = now_ms;
        _state_ms = now_ms;
    }
    const uint32_t quiet = now_ms - _last_ms;  // wrap-safe
    switch (_state) {
        case IdleState::Awake:
            if (quiet >= _cfg.drowsy_after_ms) setState(IdleState::Drowsy, now_ms);
            break;
        case IdleState::Drowsy:
            if (quiet >= _cfg.asleep_after_ms) setState(IdleState::Asleep, now_ms);
            break;
        case IdleState::Waking:
            if (now_ms - _state_ms >= _cfg.waking_ms) {
                setState(IdleState::Awake, now_ms);
                _awake_pending = true;
            }
            break;
        case IdleState::Asleep:
            break;
    }

    _closure = 0.0f;
    switch (_state) {
        case IdleState::Drowsy: {
            // Sets in over drowsy_ramp_ms, up to 0.7: drowsy, not yet asleep.
            const float t = static_cast<float>(now_ms - _state_ms) / static_cast<float>(_cfg.drowsy_ramp_ms);
            _sleepiness   = 0.7f * (t > 1.0f ? 1.0f : t);
            break;
        }
        case IdleState::Asleep: {
            _sleepiness   = 1.0f;
            // The lids breathe: nearly shut, opening a crack and closing again.
            const float ph = static_cast<float>((now_ms - _state_ms) % _cfg.breath_ms) / static_cast<float>(_cfg.breath_ms);
            _closure       = 0.75f + 0.2f * std::cos(ph * 6.2831853f);
            break;
        }
        case IdleState::Awake:
        case IdleState::Waking:
            _sleepiness = 0.0f;
            break;
    }
}

}  // namespace face
