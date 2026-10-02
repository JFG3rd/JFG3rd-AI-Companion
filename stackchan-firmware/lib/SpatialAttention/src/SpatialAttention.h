// SpatialAttention: which person the head attends to, from the radar alone.
//
// Input: once per radar frame, up to three detections in body coordinates
// (+x = the robot's right, +y = ahead, origin under the head's yaw axis; the
// head's RadarCalibration has already been applied). Pure C++, host-tested.
//
// What the LD2450 taught us on the unit (HARDWARE.md, 2026-10-01):
//   * it drops people who stand still, so a track coasts for coast_ms without
//     detections before it is given up;
//   * it reports ghosts (reflections) that sit still at one spot, so a track
//     that never moved for static_after_ms is "static", its spot is remembered,
//     and static tracks are never attended to. A track that moved, or the one
//     being followed, never turns static.
//
// Selection (user decision 2026-10-01): the nearest person. A nearer one takes
// over only when it is switch_margin_mm nearer for switch_hold_ms, so two
// people at about the same distance don't make the head flick back and forth.
#pragma once

#include <cstddef>
#include <cstdint>

namespace attention {

struct Detection {
    int16_t x_mm       = 0;
    int16_t y_mm       = 0;
    int8_t slot        = -1;  // LD2450 slot (0..2), reported as presence.active_target
};

enum class State : uint8_t {
    NoTarget,         // nobody (or only ghosts)
    Acquired,         // a new target, being confirmed
    Following,        // the normal case
    TemporarilyLost,  // the target's detections stopped; coasting at its last place
    Reacquiring,      // it came back after being lost
    Released,         // it is gone; hold for release_ms, then NoTarget
};
const char* toString(State s);

struct Config {
    int32_t gate_mm            = 450;    // association radius around a track's prediction
    uint32_t confirm_hits      = 3;      // detections before a new track can be attended to
    uint32_t lost_after_ms     = 600;    // no detection this long: TemporarilyLost
    uint32_t coast_ms          = 3000;   // no detection this long: the track is dropped
    uint32_t acquire_ms        = 400;    // Acquired / Reacquiring -> Following
    uint32_t release_ms        = 10000;  // Released -> NoTarget (the head then eases to neutral)
    uint32_t static_after_ms   = 30000;  // never moved for this long: static (a ghost)
    int32_t static_move_mm     = 200;    // "moved" = this far from where it appeared
    int32_t ghost_radius_mm    = 350;    // a new track this close to a learned ghost spot starts static
    uint32_t ghost_forget_ms   = 600000; // a ghost spot not seen for this long is forgotten
    int32_t switch_margin_mm   = 200;    // a challenger must be this much nearer ...
    uint32_t switch_hold_ms    = 500;    // ... for this long
    float alpha                = 0.5f;   // alpha-beta filter gains
    float beta                 = 0.15f;
    float max_speed_mm_s       = 2000.0f;
    uint32_t predict_ms        = 100;    // the output looks this far ahead
    uint32_t max_extrapolate_ms = 300;   // never extrapolate a coasting track further than this
};

constexpr size_t kMaxTracks = 4;
constexpr size_t kMaxGhosts = 4;

struct Track {
    bool active          = false;
    uint8_t id           = 0;
    float x = 0.0f, y = 0.0f;    // filtered, mm
    float vx = 0.0f, vy = 0.0f;  // mm/s
    float ox = 0.0f, oy = 0.0f;  // where it appeared
    float max_moved      = 0.0f; // furthest from (ox, oy) so far
    uint32_t first_ms    = 0;
    uint32_t last_hit_ms = 0;
    uint32_t hits        = 0;
    bool is_static       = false;
    bool ever_moved      = false;
    int8_t slot          = -1;   // slot of its last detection
};

struct Output {
    State state       = State::NoTarget;
    bool has_target   = false;  // a place to look at (Acquired .. Released)
    uint8_t track_id  = 0;
    float x_mm = 0.0f, y_mm = 0.0f;   // predicted position
    float vx_mm_s = 0.0f, vy_mm_s = 0.0f;
    int8_t slot       = -1;     // slot of the target in the latest frame, -1 if not detected
    uint32_t state_ms = 0;      // time in the current state
    uint8_t tracks    = 0;      // active tracks
    uint8_t ghosts    = 0;      // learned ghost spots
};

class SpatialAttention {
public:
    explicit SpatialAttention(const Config& cfg = Config{}) : _cfg(cfg) {}

    // One radar frame. `n` may be 0 (nobody detected in this frame).
    void update(uint32_t now_ms, const Detection* dets, size_t n);
    // Time-based transitions when no frames arrive (radar down). Cheap.
    void tick(uint32_t now_ms);
    void reset();

    const Output& output() const { return _out; }
    const Track* tracks() const { return _tracks; }
    const Config& config() const { return _cfg; }

private:
    void associate(uint32_t now_ms, const Detection* dets, size_t n);
    void classify(uint32_t now_ms);
    void select(uint32_t now_ms);
    void refreshOutput(uint32_t now_ms);
    void setState(State s, uint32_t now_ms);
    Track* find(uint8_t id);
    bool candidate(const Track& t) const;
    float range(const Track& t) const;
    bool nearGhost(float x, float y) const;
    void learnGhost(const Track& t, uint32_t now_ms);

    Config _cfg;
    Track _tracks[kMaxTracks];
    struct Ghost {
        bool used        = false;
        float x = 0.0f, y = 0.0f;
        uint32_t last_ms = 0;
    } _ghosts[kMaxGhosts];
    uint8_t _next_id         = 1;
    bool _has_target         = false;
    uint8_t _target          = 0;
    uint8_t _challenger      = 0;
    uint32_t _challenge_ms   = 0;
    uint32_t _released_ms    = 0;
    State _state             = State::NoTarget;
    uint32_t _state_since    = 0;
    uint32_t _last_now       = 0;
    Output _out;
};

}  // namespace attention
