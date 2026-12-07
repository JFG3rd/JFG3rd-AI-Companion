// EyeContact: the face in the head camera fine-tunes where the head looks (M9 slice 2, 2026-12-06).
//
// The radar gives the person's direction (body coordinates, GazeController::directionTo); it is off by a few
// degrees, more so near the edges, and aims at a guessed face height. The Pi finds faces in the head camera's
// live view and sends each with the pose the head had when that frame was taken (the stamp). Here:
//  - the face's direction = the stamp pose + the face's offset in the image (through the camera's field of view);
//  - it counts only near the radar target's direction (gate_deg: it is that person), only while fresh (hold_ms);
//  - the output is a correction to add to the radar direction: limited, with a dead zone, smoothed, and fading
//    back to zero when no face comes.
// Pure C++ (no Arduino): native tests in test/test_eye_contact.
#pragma once

#include <cstdint>

namespace eyecontact {

struct Config {
    float hfov_deg     = 62.0f;  // the GC0308's field of view (measured on the unit; Config.h)
    float vfov_deg     = 48.0f;
    float x_sign       = 1.0f;   // +1: image right is the robot's right (+yaw); -1 if the picture is mirrored
    float gate_deg     = 15.0f;  // a face further than this from the radar target is someone or something else
    float max_corr_deg = 10.0f;  // the yaw correction never exceeds this
    // Up and down: the radar knows where a person is but not how high the face is (it assumes a fixed rise),
    // so the camera may move the aim much further in pitch (user, 2026-12-07: it stopped ~35 deg up).
    float gate_pitch_deg     = 15.0f;
    float max_corr_pitch_deg = 10.0f;
    float dead_deg     = 1.0f;   // smaller changes of the wanted correction are ignored (no hunting)
    uint32_t hold_ms   = 1000;   // a face older than this no longer counts
    float tau_s        = 0.35f;  // smoothing of the correction
    float min_score    = 0.6f;
};

struct Face {
    float x         = 0.0f;  // -1..1 from the image centre, to the image's right
    float y         = 0.0f;  // -1..1, down
    float score     = 0.0f;
    float yaw_deg   = 0.0f;  // the stamp: the head's pose when the frame was taken
    float pitch_deg = 0.0f;
};

struct Correction {
    float yaw_deg   = 0.0f;
    float pitch_deg = 0.0f;
    bool active     = false;  // a fresh face within the gate is steering
};

class EyeContact {
public:
    explicit EyeContact(const Config& cfg = Config{}) : _cfg(cfg) {}

    void setConfig(const Config& cfg) { _cfg = cfg; }
    void setEnabled(bool on);
    bool enabled() const { return _enabled; }

    // A face from the Pi (received at now_ms); none() when the latest frame had none.
    void face(const Face& f, uint32_t now_ms);
    void none(uint32_t now_ms);

    // Each gaze update (AUTO_TRACK with a radar target): the radar direction now -> the correction to add.
    const Correction& update(float radar_yaw_deg, float radar_pitch_deg, uint32_t now_ms, float dt_s);
    // No radar target (or not following): the correction fades out.
    const Correction& idle(float dt_s);
    void reset();

    const Correction& correction() const { return _out; }
    // The last face's direction (for the status); valid if hasFace().
    bool hasFace() const { return _have_face; }
    uint32_t faceAgeMs(uint32_t now_ms) const { return _have_face ? now_ms - _face_at : 0; }
    float faceYaw() const { return _face_yaw; }
    float facePitch() const { return _face_pitch; }

private:
    void smoothTo(float yaw, float pitch, float dt_s);

    Config _cfg;
    bool _enabled     = true;
    bool _have_face   = false;
    uint32_t _face_at = 0;
    float _face_yaw   = 0.0f;
    float _face_pitch = 0.0f;
    float _want_yaw   = 0.0f;
    float _want_pitch = 0.0f;
    Correction _out;
};

}  // namespace eyecontact
