// Cooperative scheduling helper for the non-blocking main loop.
// Each subsystem owns one RateLimiter so sensor, motion, display and
// telemetry rates stay independent of each other.
#pragma once

#include <cstdint>

class RateLimiter {
public:
    // hz <= 0 means "every call" (e.g. drain radar bytes on every loop pass).
    explicit RateLimiter(float hz = 0.0f) { setHz(hz); }

    void setHz(float hz) { _period_ms = hz > 0.0f ? static_cast<uint32_t>(1000.0f / hz) : 0; }
    uint32_t periodMs() const { return _period_ms; }

    // Returns true when the period has elapsed; wrap-safe with millis().
    bool due(uint32_t now_ms)
    {
        if (_period_ms == 0) {
            return true;
        }
        if (!_armed || now_ms - _last_ms >= _period_ms) {
            _armed   = true;
            _last_ms = now_ms;
            return true;
        }
        return false;
    }

    void reset() { _armed = false; }

private:
    uint32_t _period_ms = 0;
    uint32_t _last_ms   = 0;
    bool _armed         = false;
};
