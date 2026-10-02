#include "SpatialAttention.h"

#include <cmath>

namespace attention {

const char* toString(State s)
{
    switch (s) {
        case State::NoTarget:        return "no_target";
        case State::Acquired:        return "acquired";
        case State::Following:       return "following";
        case State::TemporarilyLost: return "temporarily_lost";
        case State::Reacquiring:     return "reacquiring";
        case State::Released:        return "released";
    }
    return "no_target";
}

namespace {
float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}
}  // namespace

void SpatialAttention::reset()
{
    *this = SpatialAttention(_cfg);
}

Track* SpatialAttention::find(uint8_t id)
{
    for (Track& t : _tracks) {
        if (t.active && t.id == id) return &t;
    }
    return nullptr;
}

float SpatialAttention::range(const Track& t) const
{
    return std::hypot(t.x, t.y);
}

bool SpatialAttention::candidate(const Track& t) const
{
    return t.active && !t.is_static && t.hits >= _cfg.confirm_hits;
}

bool SpatialAttention::nearGhost(float x, float y) const
{
    for (const Ghost& g : _ghosts) {
        if (g.used && std::hypot(x - g.x, y - g.y) <= static_cast<float>(_cfg.ghost_radius_mm)) return true;
    }
    return false;
}

void SpatialAttention::learnGhost(const Track& t, uint32_t now_ms)
{
    Ghost* slot = nullptr;
    for (Ghost& g : _ghosts) {
        if (g.used && std::hypot(t.x - g.x, t.y - g.y) <= static_cast<float>(_cfg.ghost_radius_mm)) {
            slot = &g;  // the same spot: refresh it
            break;
        }
    }
    if (!slot) {
        for (Ghost& g : _ghosts) {
            if (!g.used) {
                slot = &g;
                break;
            }
        }
    }
    if (!slot) {  // full: replace the stalest
        slot = &_ghosts[0];
        for (Ghost& g : _ghosts) {
            if (g.last_ms < slot->last_ms) slot = &g;
        }
    }
    slot->used    = true;
    slot->x       = t.x;
    slot->y       = t.y;
    slot->last_ms = now_ms;
}

void SpatialAttention::associate(uint32_t now_ms, const Detection* dets, size_t n)
{
    // Greedy nearest-pair association against each track's prediction.
    bool det_used[3]          = {false, false, false};
    bool trk_used[kMaxTracks] = {};
    n                         = n > 3 ? 3 : n;
    for (;;) {
        float best = static_cast<float>(_cfg.gate_mm);
        int bi = -1, bj = -1;
        for (size_t i = 0; i < kMaxTracks; ++i) {
            const Track& t = _tracks[i];
            if (!t.active || trk_used[i]) continue;
            const float dt = static_cast<float>(now_ms - t.last_hit_ms) / 1000.0f;
            const float px = t.x + t.vx * clampf(dt, 0.0f, 0.3f);
            const float py = t.y + t.vy * clampf(dt, 0.0f, 0.3f);
            for (size_t j = 0; j < n; ++j) {
                if (det_used[j]) continue;
                const float d = std::hypot(dets[j].x_mm - px, dets[j].y_mm - py);
                if (d < best) {
                    best = d;
                    bi   = static_cast<int>(i);
                    bj   = static_cast<int>(j);
                }
            }
        }
        if (bi < 0) break;
        trk_used[bi] = det_used[bj] = true;
        Track& t       = _tracks[bi];
        const float dt = clampf(static_cast<float>(now_ms - t.last_hit_ms) / 1000.0f, 0.02f, 1.0f);
        const float px = t.x + t.vx * dt, py = t.y + t.vy * dt;
        const float rx = dets[bj].x_mm - px, ry = dets[bj].y_mm - py;
        t.x  = px + _cfg.alpha * rx;
        t.y  = py + _cfg.alpha * ry;
        t.vx = clampf(t.vx + _cfg.beta * rx / dt, -_cfg.max_speed_mm_s, _cfg.max_speed_mm_s);
        t.vy = clampf(t.vy + _cfg.beta * ry / dt, -_cfg.max_speed_mm_s, _cfg.max_speed_mm_s);
        t.last_hit_ms = now_ms;
        ++t.hits;
        t.slot = dets[bj].slot;
        const float moved = std::hypot(t.x - t.ox, t.y - t.oy);
        if (moved > t.max_moved) t.max_moved = moved;
        if (t.max_moved >= static_cast<float>(_cfg.static_move_mm)) {
            t.ever_moved = true;
            t.is_static  = false;  // it moved after all: a person, not a ghost
        }
    }
    // Tracks without a detection in this frame: not in the frame any more.
    for (size_t i = 0; i < kMaxTracks; ++i) {
        if (_tracks[i].active && !trk_used[i]) _tracks[i].slot = -1;
    }
    // Unmatched detections start new tracks (replacing the longest-silent one if full).
    for (size_t j = 0; j < n; ++j) {
        if (det_used[j]) continue;
        Track* slot = nullptr;
        for (Track& t : _tracks) {
            if (!t.active) {
                slot = &t;
                break;
            }
        }
        if (!slot) {
            for (Track& t : _tracks) {
                if (_has_target && t.id == _target) continue;  // never evict the target
                if (!slot || t.last_hit_ms < slot->last_hit_ms) slot = &t;
            }
        }
        if (!slot) continue;
        Track t;
        t.active      = true;
        t.id          = _next_id++;
        if (_next_id == 0) _next_id = 1;
        t.x = t.ox    = dets[j].x_mm;
        t.y = t.oy    = dets[j].y_mm;
        t.first_ms    = now_ms;
        t.last_hit_ms = now_ms;
        t.hits        = 1;
        t.slot        = dets[j].slot;
        t.is_static   = nearGhost(t.x, t.y);
        *slot         = t;
    }
}

void SpatialAttention::classify(uint32_t now_ms)
{
    for (Track& t : _tracks) {
        if (!t.active) continue;
        if (now_ms - t.last_hit_ms > _cfg.coast_ms) {
            t.active = false;  // gone
            continue;
        }
        // Never moved for long: a ghost. The followed target is exempt: someone
        // sitting still at the desk is still the person being looked at (their
        // radar jitter is often below static_move_mm). Ghosts matter when the
        // target drops out: then the head must not turn to one.
        const bool followed = _has_target && t.id == _target;
        if (!t.ever_moved && !followed && now_ms - t.first_ms >= _cfg.static_after_ms) {
            t.is_static = true;
        }
        if (t.is_static && now_ms - t.last_hit_ms < _cfg.lost_after_ms) learnGhost(t, now_ms);
    }
    for (Ghost& g : _ghosts) {
        if (g.used && now_ms - g.last_ms > _cfg.ghost_forget_ms) g.used = false;
    }
}

void SpatialAttention::setState(State s, uint32_t now_ms)
{
    if (s != _state) {
        _state       = s;
        _state_since = now_ms;
    }
}

void SpatialAttention::select(uint32_t now_ms)
{
    // Nearest candidate overall.
    const Track* nearest = nullptr;
    for (const Track& t : _tracks) {
        if (candidate(t) && (!nearest || range(t) < range(*nearest))) nearest = &t;
    }
    Track* current = _has_target ? find(_target) : nullptr;
    if (current && !candidate(*current)) current = nullptr;  // dropped, or turned out a ghost

    if (!current) {
        if (nearest) {
            const bool was_lost = _state == State::Released;
            _has_target         = true;
            _target             = nearest->id;
            _challenger         = 0;
            setState(was_lost ? State::Reacquiring : State::Acquired, now_ms);
        } else if (_has_target) {
            _has_target  = false;  // the target is gone and nobody else is here
            _released_ms = now_ms;
            setState(State::Released, now_ms);
        } else if (_state == State::Released && now_ms - _released_ms >= _cfg.release_ms) {
            setState(State::NoTarget, now_ms);
        }
        return;
    }

    // A challenger must be clearly nearer, for a while.
    if (nearest && nearest->id != current->id &&
        range(*nearest) + static_cast<float>(_cfg.switch_margin_mm) <= range(*current)) {
        if (_challenger != nearest->id) {
            _challenger   = nearest->id;
            _challenge_ms = now_ms;
        } else if (now_ms - _challenge_ms >= _cfg.switch_hold_ms) {
            _target     = nearest->id;
            _challenger = 0;
            setState(State::Acquired, now_ms);
            current = find(_target);
        }
    } else {
        _challenger = 0;
    }

    // Lost / back / settled.
    const bool silent = now_ms - current->last_hit_ms >= _cfg.lost_after_ms;
    switch (_state) {
        case State::Acquired:
        case State::Reacquiring:
            if (silent) setState(State::TemporarilyLost, now_ms);
            else if (now_ms - _state_since >= _cfg.acquire_ms) setState(State::Following, now_ms);
            break;
        case State::Following:
            if (silent) setState(State::TemporarilyLost, now_ms);
            break;
        case State::TemporarilyLost:
            if (!silent) setState(State::Reacquiring, now_ms);
            break;
        case State::NoTarget:
        case State::Released:
            setState(State::Acquired, now_ms);
            break;
    }
}

void SpatialAttention::refreshOutput(uint32_t now_ms)
{
    Output o;
    o.state    = _state;
    o.state_ms = now_ms - _state_since;
    for (const Track& t : _tracks) o.tracks += t.active ? 1 : 0;
    for (const Ghost& g : _ghosts) o.ghosts += g.used ? 1 : 0;
    const Track* t = _has_target ? find(_target) : nullptr;
    if (t) {
        const uint32_t since = now_ms - t->last_hit_ms;
        uint32_t ahead       = since + _cfg.predict_ms;
        if (ahead > _cfg.max_extrapolate_ms) ahead = _cfg.max_extrapolate_ms;
        const float s = static_cast<float>(ahead) / 1000.0f;
        o.has_target  = true;
        o.track_id    = t->id;
        o.x_mm        = t->x + t->vx * s;
        o.y_mm        = t->y + t->vy * s;
        o.vx_mm_s     = t->vx;
        o.vy_mm_s     = t->vy;
        o.slot        = t->slot;
    } else if (_state == State::Released) {
        o.has_target = true;  // hold where the target was last
        o.x_mm       = _out.x_mm;
        o.y_mm       = _out.y_mm;
    }
    _out = o;
}

void SpatialAttention::update(uint32_t now_ms, const Detection* dets, size_t n)
{
    _last_now = now_ms;
    associate(now_ms, dets, n);
    classify(now_ms);
    select(now_ms);
    refreshOutput(now_ms);
}

void SpatialAttention::tick(uint32_t now_ms)
{
    _last_now = now_ms;
    classify(now_ms);
    select(now_ms);
    refreshOutput(now_ms);
}

}  // namespace attention
