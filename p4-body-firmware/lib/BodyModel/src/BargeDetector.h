// BargeDetector: is someone talking over the robot? (slice F, barge-in by voice)
//
// Fed once per 20 ms frame while the speaker plays, with the loudness (RMS) of the
// microphone after the echo canceller and its residual-echo suppressor. What is left
// of the robot's own voice there is mostly far below a nearby voice, in short bursts
// (measured 2026-12-04: after the canceller settled, no 300 ms stretch stayed above
// -47 dBFS; a voice 60-70 cm away is about -35..-25 dBFS). So: speech is a run of
// frames above a level, the louder of a quiet room (-55 dBFS) and the learned noise
// floor, plus a margin. Pure C++, no ESP-IDF: tested natively.
#pragma once

#include <cstdint>

namespace audio {

struct BargeConfig {
    float margin_db     = 10.0f;   // above the quiet-room level (or the louder noise floor)
    float quiet_room_db = -55.0f;  // the threshold never goes below quiet_room_db + margin_db
    int need_frames     = 15;      // 300 ms of speech
    int max_gap         = 3;       // frames below the threshold that do not break it (between syllables)
    int warmup_frames   = 25;      // 0.5 s after the speaker starts: learn, never fire
    float floor_rise_db_per_frame = 0.05f;  // the noise floor creeps up 2.5 dB/s, drops at once
};

class BargeDetector {
public:
    explicit BargeDetector(const BargeConfig& cfg = BargeConfig()) : _cfg(cfg) {}

    // The speaker has been quiet: the next sound starts a new warm-up. The floor is kept.
    void restart();
    // One frame while the speaker plays: true once per restart, when speech over it is detected.
    bool feed(float clean_rms);

    void setMarginDb(float db) { _cfg.margin_db = db; }
    float marginDb() const { return _cfg.margin_db; }
    float floorDb() const { return _floor_db; }
    float thresholdDb() const;

private:
    BargeConfig _cfg;
    float _floor_db = -200.0f;  // the room after the canceller (dBFS); unset until the first frame
    int _frames     = 0;        // since restart()
    int _run        = 0;        // frames of the current speech run
    int _gap        = 0;
    bool _fired     = false;    // once per restart
};

}  // namespace audio
