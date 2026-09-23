#include "RadarAnalysis.h"

namespace ld2450 {

const char* toString(RadarStatus s)
{
    switch (s) {
        case RadarStatus::Ok:
            return "OK";
        case RadarStatus::Stale:
            return "STALE";
        case RadarStatus::NoData:
        default:
            return "NO_DATA";
    }
}

RadarStatus classifyStatus(uint32_t valid_frames, uint32_t last_frame_age_ms, uint32_t stale_after_ms)
{
    if (valid_frames == 0) {
        return RadarStatus::NoData;
    }
    return last_frame_age_ms > stale_after_ms ? RadarStatus::Stale : RadarStatus::Ok;
}

int selectNearest(const Frame& frame)
{
    int best          = -1;
    int64_t best_dist = 0;
    for (int i = 0; i < static_cast<int>(kMaxTargets); ++i) {
        const Target& t = frame.targets[i];
        if (!t.valid) {
            continue;
        }
        const int64_t d = static_cast<int64_t>(t.x_mm) * t.x_mm + static_cast<int64_t>(t.y_mm) * t.y_mm;
        if (best < 0 || d < best_dist) {
            best      = i;
            best_dist = d;
        }
    }
    return best;
}

void FrameRateMeter::update(uint32_t now_ms)
{
    if (!_started) {
        _started      = true;
        _window_start = now_ms;
        _count        = 0;
        return;
    }
    const uint32_t elapsed = now_ms - _window_start;
    if (elapsed < _window_ms) {
        return;
    }
    _hz           = static_cast<float>(_count) * 1000.0f / static_cast<float>(elapsed);
    _count        = 0;
    _window_start = now_ms;
}

}  // namespace ld2450
