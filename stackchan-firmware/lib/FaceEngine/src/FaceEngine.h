// FaceEngine: draws FaceParams on the CoreS3 screen.
//
// Milestone 3, basic version: rounded eyes with pupils and a highlight, the
// upper lid as a slanted cut (angry / sad), the lower lid rising for a happy
// squint, blinks on top, and a curved mouth that can open. Anti-aliased
// shapes into a full-screen PSRAM sprite; the frame is pushed only when its
// quantized parameters changed, so a resting face costs no display time and
// the radar/servo loop keeps its rate. Later M3 work (lid curves, spring
// dynamics, brows, the desktop simulator) builds on this.
#pragma once

#include <M5GFX.h>

#include "FaceParams.h"

// How the face looks: its colours (0xRRGGBB) and optional features. Set from
// the Pi (face_style message: panel, console, later voice) and kept in NVS.
// Same order as proto::FaceShape / HairStyle / NoseShape (checked in App.cpp).
// Helmet: a robot head, between Eilik and the movie "Robots": a rounded shell
// (`shell`) with a stripe on top and ear discs (`accent`), and a dark visor
// (`face`) in which the eyes and the mouth glow; brows sit on the shell.
enum class FaceShape : uint8_t { Full, Oval, Round, Square, Helmet };
enum class HairStyle : uint8_t { None, Short, Bangs, Long, Bun, Spiky };
enum class NoseShape : uint8_t { None, Button, Dot, Triangle, Round, Natural };

struct FaceStyle {
    uint32_t face       = 0x000000;  // the face; the whole screen with FaceShape::Full
    uint32_t background = 0x000000;  // around a shaped face
    uint32_t eyes       = 0xFFFFFF;  // eye whites (and the pupil highlight)
    uint32_t pupils     = 0x14204A;
    uint32_t features   = 0xFFFFFF;  // brows, nose, mouth, closed-eye lines
    uint32_t hair_color = 0x3A2A20;
    FaceShape shape     = FaceShape::Full;
    HairStyle hair      = HairStyle::None;
    NoseShape nose      = NoseShape::Button;
    bool brows          = true;
    bool lashes         = false;
    bool lips_set       = false;     // false: the mouth uses `features`
    uint32_t lips       = 0xFFFFFF;
    uint8_t size_pct    = 95;        // the face's width, 60..100 % (the name is from when it was one size)
    uint8_t height_pct  = 95;        // the face's height, 60..100 % (anchored at the bottom: the neck is below)
    uint32_t shell      = 0xF2F4F5;  // FaceShape::Helmet: the head's shell ...
    uint32_t accent     = 0x5FD3CC;  // ... and its stripe and ear bolts
    uint16_t nose_pct   = 100;       // the nose's size, 50..250 % (appended: older saves end before it)
};

class FaceEngine {
public:
    // `display`: the screen (M5GFX), or any LovyanGFX target such as an
    // off-screen canvas (the expression gallery on the Mac draws into one).
    bool begin(lgfx::LovyanGFX& display);
    // Takes effect on the next frame (redrawn in full).
    void setStyle(const FaceStyle& s);
    const FaceStyle& style() const { return _style; }
    // Draws and pushes when the frame differs from the last one; `force`
    // always redraws (e.g. after another screen covered the face).
    // Returns true when a frame was pushed.
    bool render(const face::FaceParams& p, float blink_closure, bool force = false);
    // Marks in the strip right of the face area, top down (drawn with the next frame, which is then
    // drawn in full): the body's speaker muted (a crossed-out speaker), privacy on (a crossed-out eye,
    // 2026-12-06), the head camera open (a camera with a red dot).
    static constexpr uint8_t kMarkMuted   = 1;
    static constexpr uint8_t kMarkPrivacy = 2;
    static constexpr uint8_t kMarkCamera  = 4;
    void setMarks(uint8_t marks)
    {
        if (marks != _marks) {
            _marks         = marks;
            _style_changed = true;  // the strip is repainted with the rest of the screen
        }
    }
    // Time the last pushed frame took (draw + push), in microseconds.
    uint32_t lastFrameUs() const { return _last_frame_us; }
    // ... of which sending it to the display (the CPU waits for the SPI transfer), and the pixels sent.
    uint32_t lastPushUs() const { return _last_push_us; }
    uint32_t lastPushPixels() const { return _last_push_px; }
    // The whole screen as the last frame left it (2026-12-13, the combined screenshot): the base layer
    // or the plain face colour, the face area, the marks; RGB565 big-endian into `dst` (w x h x 2 bytes).
    // False if `dst` is too small or no frame was drawn yet. Only from the task that renders.
    bool snapshot(uint8_t* dst, size_t cap, int& w, int& h);

private:
    void drawEye(int cx, int cy, const face::EyeParams& e, float gx, float gy, float closure, bool inner_right);
    void drawBrow(int cx, const face::EyeParams& e, bool inner_right);
    void drawNose();
    void drawNaturalNose(int x, int y, float k);  // NoseShape::Natural, in the skin's own tones
    void drawBase();  // background, face shape and hair: only when the style changes
    void drawMouth(const face::FaceParams& p);
    void drawMarks(lgfx::LovyanGFX& d);  // the symbols: on the display, or into a snapshot
    void pushFace();   // the face area to the display
    // Face-area coordinates scaled by the face size around the bottom centre
    // of the screen (screen x 160, y 240 = area x 116, y 236): the head sits on
    // the body's neck, so a smaller face stays on the bottom edge.
    float AX(float x) const { return 116.0f + (x - 116.0f) * _kx; }
    float AY(float y) const { return 236.0f + (y - 236.0f) * _ky; }
    bool scaled() const { return _kx < 0.995f || _ky < 0.995f; }
    // Eyes, nose and mouth: inside the helmet's visor they are fitted around the
    // visor's centre (area x 116, y 144) by _fk; elsewhere FX/FY equal AX/AY.
    float FX(float x) const { return AX(116.0f) + (x - 116.0f) * _kx * _fk; }
    float FY(float y) const { return AY(144.0f) + (y - 144.0f) * _ky * _fk; }
    bool helmet() const { return _style.shape == FaceShape::Helmet; }

    lgfx::LovyanGFX* _display = nullptr;
    M5Canvas _canvas;
    M5Canvas _base;          // full screen, PSRAM: background + face shape + hair
    bool _base_ok = false;
    bool _canvas_dma = false;  // the face canvas is in internal RAM: pushed by DMA
    FaceStyle _style;
    // _style in RGB565 for drawing.
    uint16_t _c_face = 0, _c_eyes = 0xFFFF, _c_pupils = 0, _c_features = 0xFFFF;
    uint16_t _c_background = 0, _c_hair = 0, _c_hair_edge = 0, _c_lips = 0xFFFF;
    uint16_t _c_shell = 0xFFFF, _c_shell_edge = 0xBDF7, _c_accent = 0x5EB9;
    void drawHelmet(M5Canvas& b);
    float _kx = 0.95f;  // FaceStyle::size_pct / 100 (width)
    float _ky = 0.95f;  // FaceStyle::height_pct / 100
    float _fk = 1.0f;   // the features' extra scale (0.72 in the helmet's visor)
    bool _style_changed = true;
    uint8_t _marks      = 0;
    bool _ok = false;
    int32_t _key[16] = {};
    bool _have_key   = false;
    uint32_t _last_frame_us = 0;
    uint32_t _last_push_us  = 0;
    uint32_t _last_push_px  = 0;
};
