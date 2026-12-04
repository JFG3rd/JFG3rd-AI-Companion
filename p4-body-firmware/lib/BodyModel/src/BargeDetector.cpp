#include "BargeDetector.h"

#include <algorithm>
#include <cmath>

namespace audio {
namespace {
constexpr float kSilentDb = -90.0f;  // a frame this quiet carries nothing

float dbfs(float rms) { return rms > 0.0f ? 20.0f * std::log10(rms / 32768.0f) : kSilentDb; }
}  // namespace

void BargeDetector::restart()
{
    _frames = 0;
    _run    = 0;
    _gap    = 0;
    _fired  = false;
}

float BargeDetector::thresholdDb() const
{
    return std::max(_cfg.quiet_room_db, _floor_db) + _cfg.margin_db;
}

bool BargeDetector::feed(float clean_rms)
{
    const float clean = std::max(dbfs(clean_rms), kSilentDb);
    ++_frames;
    const bool above = clean > thresholdDb();

    // The floor learns from what is not speech: it follows a quieter room at once, a louder one slowly.
    if (!above || _floor_db < -199.0f) {
        if (_floor_db < -199.0f || clean < _floor_db) {
            _floor_db = clean;
        } else {
            _floor_db = std::min(clean, _floor_db + _cfg.floor_rise_db_per_frame);
        }
    }

    if (_fired || _frames <= _cfg.warmup_frames) {
        return false;
    }
    if (above) {
        ++_run;
        _gap = 0;
    } else if (_run > 0 && ++_gap > _cfg.max_gap) {
        _run = 0;
        _gap = 0;
    }
    if (_run >= _cfg.need_frames) {
        _fired = true;
        return true;
    }
    return false;
}

}  // namespace audio
