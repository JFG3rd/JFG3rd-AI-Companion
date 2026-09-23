// Pure radar helpers shared by RadarTracker and native tests:
// link-health classification, frame-rate measurement, provisional target choice.
#pragma once

#include <cstdint>

#include "LD2450Parser.h"

namespace ld2450 {

enum class RadarStatus : uint8_t {
    NoData,  // no valid frame since boot
    Stale,   // had frames, but none recently
    Ok,
};

const char* toString(RadarStatus s);

RadarStatus classifyStatus(uint32_t valid_frames, uint32_t last_frame_age_ms, uint32_t stale_after_ms);

// Milestone 1 policy: nearest valid target by Euclidean distance.
// Returns the slot index (0..2) or -1 when there is no target.
// Proper selection (continuity, persistence, conversational lock,
// hysteresis) replaces this in Milestone 2.
int selectNearest(const Frame& frame);

// Counts frames over a fixed window and reports frames per second.
class FrameRateMeter {
public:
    explicit FrameRateMeter(uint32_t window_ms = 1000) : _window_ms(window_ms) {}

    void onFrame() { ++_count; }
    // Call regularly; closes the window when it has elapsed.
    void update(uint32_t now_ms);
    float hz() const { return _hz; }

private:
    uint32_t _window_ms;
    uint32_t _window_start = 0;
    uint32_t _count        = 0;
    bool _started          = false;
    float _hz              = 0.0f;
};

}  // namespace ld2450
