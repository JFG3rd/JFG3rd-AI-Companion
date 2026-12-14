#include "FaceEngine.h"

#include <esp_log.h>
#include <esp_timer.h>
#if defined(ESP_PLATFORM)
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#endif

#include <algorithm>
#include <cmath>
#include <utility>
#include <cstring>

static const char* TAG = "FaceEngine";

namespace {

// The face is drawn into a sprite that covers only the face area, not the
// whole screen: in internal RAM (fast to draw, fast to push) when it fits.
// A full-screen PSRAM sprite took ~57 ms per frame, blocking the main loop.
constexpr int kAreaX = 44;   // sprite origin on the screen
constexpr int kAreaY = 4;
constexpr int kAreaW = 232;
constexpr int kAreaH = 232;

// Layout in sprite coordinates (screen position minus kAreaX / kAreaY): on the
// 320x240 screen the eyes sit at x 98 / 222, y 110; the nose at 160, 158; the
// mouth at 160, 194. Raised brows need the room above the eyes.
constexpr int kEyeW      = 78;   // eye width
constexpr int kEyeH      = 96;   // eye height at open = 1
constexpr int kEyeY      = 110 - kAreaY;
constexpr int kEyeLeftX  = 98 - kAreaX;
constexpr int kEyeRightX = 222 - kAreaX;
constexpr int kPupilR    = 20;
constexpr int kNoseX     = 160 - kAreaX;
constexpr int kNoseY     = 158 - kAreaY;
constexpr int kMouthX    = 160 - kAreaX;
constexpr int kMouthY    = 194 - kAreaY;
constexpr int kMouthW    = 90;

constexpr uint16_t kMouthIn = 0x7000;  // dark red

uint16_t to565(uint32_t rgb) { return lgfx::color565((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF); }
uint32_t darker(uint32_t rgb)  // ~65 %: outlines for hair
{
    return (((rgb >> 16) & 0xFF) * 65 / 100) << 16 | (((rgb >> 8) & 0xFF) * 65 / 100) << 8 | (rgb & 0xFF) * 65 / 100;
}

int q(float v, float step) { return static_cast<int>(std::lround(v / step)); }

}  // namespace

// The face area to the display (2026-12-10). pushSprite sent the 107 KB in 32 KB SPI transfers and spun
// on the CPU until each was out: ~22 ms of core 0 per frame, the screen task's largest cost. Now: bands
// under 32 KB, each one sent by DMA while the task sleeps; the CPU only starts them.
void FaceEngine::pushFace()
{
#if defined(ESP_PLATFORM)
    if (_canvas_dma) {
        constexpr int kBand = 58;  // rows: 58 x 232 px x 2 bytes = 26.9 KB, one transfer (~5.4 ms at 40 MHz)
        const auto* px = static_cast<const lgfx::swap565_t*>(_canvas.getBuffer());
        _display->startWrite();
        for (int y = 0; y < kAreaH; y += kBand) {
            const int h = std::min(kBand, kAreaH - y);
            _display->pushImageDMA(kAreaX, kAreaY + y, kAreaW, h, px + y * kAreaW);
            vTaskDelay(pdMS_TO_TICKS(4));
            while (_display->dmaBusy()) vTaskDelay(1);
        }
        _display->endWrite();
        return;
    }
#endif
    _canvas.pushSprite(_display, kAreaX, kAreaY);  // a PSRAM canvas, or off the device
}

bool FaceEngine::begin(lgfx::LovyanGFX& display)
{
    _display = &display;
    setStyle(_style);  // the default palette until the app loads the saved one
    _canvas.setColorDepth(16);
    _canvas.setPsram(false);
    _ok = _canvas.createSprite(kAreaW, kAreaH) != nullptr;
    _canvas_dma = _ok;  // internal RAM: the display's DMA reads it
    if (!_ok) {
        ESP_LOGW(TAG, "no internal RAM for the face sprite; using PSRAM (slower)");
        _canvas.setPsram(true);
        _ok = _canvas.createSprite(kAreaW, kAreaH) != nullptr;
    }
    if (!_ok) {
        ESP_LOGE(TAG, "face canvas allocation failed; face disabled");
    }
    // The base layer only changes with the style, so it can live in PSRAM.
    _base.setColorDepth(16);
    _base.setPsram(true);
    _base_ok = _base.createSprite(display.width(), display.height()) != nullptr;
    if (!_base_ok) {
        ESP_LOGW(TAG, "no memory for the base layer: face shapes and hair disabled");
    }
    return _ok;
}

void FaceEngine::setStyle(const FaceStyle& st)
{
    _style         = st;
    _c_face        = to565(st.face);
    _c_eyes        = to565(st.eyes);
    _c_pupils      = to565(st.pupils);
    _c_features    = to565(st.features);
    _c_background  = to565(st.background);
    _c_hair        = to565(st.hair_color);
    _c_hair_edge   = to565(darker(st.hair_color));
    _c_lips        = to565(st.lips_set ? st.lips : st.features);
    _c_shell       = to565(st.shell);
    _c_shell_edge  = to565(darker(st.shell));
    _c_accent      = to565(st.accent);
    _kx            = std::min(100, std::max(60, static_cast<int>(st.size_pct))) / 100.0f;    // width
    _ky            = std::min(100, std::max(60, static_cast<int>(st.height_pct))) / 100.0f;  // height
    _fk            = st.shape == FaceShape::Helmet ? 0.72f : 1.0f;  // eyes and mouth fit in the visor
    _style_changed = true;
}

bool FaceEngine::render(const face::FaceParams& p, float closure, bool force)
{
    if (!_ok) {
        return false;
    }
    if (_style_changed) {
        _style_changed = false;
        force          = true;  // new colours: repaint the whole screen
    }
    // Quantize to what is visible (about a pixel), so a face at rest is not
    // redrawn for floating-point noise.
    const float cl = std::max(closure, p.left.closure), cr = std::max(closure, p.right.closure);
    const int32_t key[16] = {
        q(p.left.open * (1.0f - cl), 0.01f), q(p.right.open * (1.0f - cr), 0.01f),
        q(p.left.lid_tilt, 0.02f),  q(p.right.lid_tilt, 0.02f),
        q(p.left.squint, 0.02f),    q(p.right.squint, 0.02f),
        q(p.left.pupil, 0.03f),     q(p.right.pupil, 0.03f),
        q(p.gaze_x, 0.02f),         q(p.gaze_y, 0.02f),
        q(p.mouth_smile, 0.03f),    q(p.mouth_open, 0.03f), q(p.mouth_width, 0.03f),
        q(p.left.brow_raise + 3.0f * p.left.brow_tilt, 0.03f), q(p.right.brow_raise + 3.0f * p.right.brow_tilt, 0.03f),
        q(p.left.brow_tilt - p.right.brow_tilt, 0.03f),
    };
    if (!force && _have_key && std::memcmp(key, _key, sizeof(key)) == 0) {
        return false;
    }
    std::memcpy(_key, key, sizeof(key));
    _have_key = true;

    const int64_t t0 = esp_timer_get_time();
    // A plain full-screen face needs no base layer: just fill.
    const bool plain = !_base_ok || (_style.shape == FaceShape::Full && _style.hair == HairStyle::None && !scaled());
    if (force) {
        // Outside the face area: another screen's leftovers, or a new style.
        if (plain) {
            _display->fillScreen(_c_face);
        } else {
            drawBase();
            _base.pushSprite(_display, 0, 0);
        }
    }
    if (plain) {
        _canvas.fillScreen(_c_face);
    } else {
        _base.pushSprite(&_canvas, -kAreaX, -kAreaY);  // this frame starts from the base layer
    }
    // The screen's left eye is the robot's right eye: its inner corner is on
    // the right, next to the nose. Everything scales with the face size,
    // anchored at the bottom centre of the screen, where the neck is.
    const int ly = static_cast<int>(FY(kEyeY));
    if (helmet()) {
        // Eyes, nose and mouth stay inside the visor, whatever the emotion: cut
        // at its edge, a little in from the rounded corners' bounding box.
        const int x0 = static_cast<int>(AX(14)), y0 = static_cast<int>(AY(66));
        const int x1 = static_cast<int>(AX(218)), y1 = static_cast<int>(AY(222));
        _canvas.setClipRect(x0, y0, x1 - x0, y1 - y0);
    }
    drawEye(static_cast<int>(FX(kEyeLeftX)), ly, p.left, p.gaze_x, p.gaze_y, closure, true);
    drawEye(static_cast<int>(FX(kEyeRightX)), ly, p.right, p.gaze_x, p.gaze_y, closure, false);
    drawNose();
    drawMouth(p);
    _canvas.clearClipRect();
    if (_style.brows) {  // on the helmet: on the shell, above the visor
        drawBrow(static_cast<int>(FX(kEyeLeftX)), p.left, true);
        drawBrow(static_cast<int>(FX(kEyeRightX)), p.right, false);
    }
    const int64_t tp = esp_timer_get_time();
    pushFace();
    _last_push_us = static_cast<uint32_t>(esp_timer_get_time() - tp);
    _last_push_px = kAreaW * kAreaH;
    if (force && _marks) {
        drawMarks(*_display);  // outside the face area: stays until the next full repaint
    }
    _last_frame_us = static_cast<uint32_t>(esp_timer_get_time() - t0);
    return true;
}

bool FaceEngine::snapshot(uint8_t* dst, size_t cap, int& w, int& h)
{
    if (!_ok || !_have_key || _display == nullptr) return false;
    w = _display->width();
    h = _display->height();
    if (dst == nullptr || cap < static_cast<size_t>(w) * h * 2) return false;
    M5Canvas shot;
    shot.setColorDepth(16);
    shot.setBuffer(dst, w, h, 16);  // the caller's buffer (not freed by the sprite): nothing allocated here
    const bool plain = !_base_ok || (_style.shape == FaceShape::Full && _style.hair == HairStyle::None && !scaled());
    if (plain) {
        shot.fillScreen(_c_face);
    } else {
        _base.pushSprite(&shot, 0, 0);
    }
    _canvas.pushSprite(&shot, kAreaX, kAreaY);
    if (_marks) drawMarks(shot);
    return true;
}

// The marks in the strip right of the face area (which ends at x 276; marks from x 281, 30 px each),
// so the face frames never draw over them.
void FaceEngine::drawMarks(lgfx::LovyanGFX& d)
{
    const uint16_t ink = 0xFFFF, red = 0xF800, back = 0x2104;  // white on dark grey: readable on every face
    constexpr int x = 284;
    int y = 6;
    if (_marks & kMarkMuted) {
        d.fillRoundRect(x - 3, y - 3, 35, 30, 6, back);
        d.fillRect(x, y + 8, 7, 9, ink);                                    // the speaker's box
        d.fillTriangle(x + 6, y + 12, x + 15, y + 2, x + 15, y + 23, ink);  // its cone
        d.drawWideLine(x + 18, y + 6, x + 28, y + 18, 3, red);              // crossed out
        d.drawWideLine(x + 28, y + 6, x + 18, y + 18, 3, red);
        y += 34;
    }
    if (_marks & kMarkPrivacy) {  // an eye crossed out, as the body's status bar shows privacy
        d.fillRoundRect(x - 3, y - 3, 35, 30, 6, back);
        d.fillEllipse(x + 14, y + 12, 13, 7, ink);
        d.fillCircle(x + 14, y + 12, 4, back);
        d.drawWideLine(x + 2, y + 22, x + 26, y + 1, 3, red);
        y += 34;
    }
    if (_marks & kMarkCamera) {  // the head camera is open
        d.fillRoundRect(x - 3, y - 3, 35, 30, 6, back);
        d.fillRoundRect(x + 1, y + 6, 26, 16, 3, ink);  // the body
        d.fillRect(x + 9, y + 3, 10, 4, ink);           // the top
        d.fillCircle(x + 14, y + 14, 5, back);          // the lens
        d.fillCircle(x + 14, y + 14, 3, ink);
        d.fillCircle(x + 26, y + 3, 3, red);            // capturing
    }
}

void FaceEngine::drawEye(int cx, int cy, const face::EyeParams& e, float gx, float gy, float closure,
                         bool inner_right)
{
    // Width scales with kx, height with ky, strokes and round things with the smaller.
    const float kx = _kx * _fk, ky = _ky * _fk, k = std::min(kx, ky);
    closure        = std::max(closure, e.closure);  // the blink, per eye
    const float h  = kEyeH * ky * e.open * (1.0f - closure);
    // Squash and stretch: a closing eye gets a little wider.
    const int w    = static_cast<int>(kEyeW * kx * (1.0f + 0.12f * closure));
    if (h < 7.0f * ky) {
        // Shut: a soft line, curved down a little like a closed eyelid.
        const int in = static_cast<int>(8 * kx), dip = static_cast<int>(4 * ky);
        _canvas.drawWideLine(cx - w / 2 + in, cy, cx, cy + dip, 3.0f * k, _c_features);
        _canvas.drawWideLine(cx, cy + dip, cx + w / 2 - in, cy, 3.0f * k, _c_features);
        return;
    }
    const int ih  = static_cast<int>(h);
    const int top = cy - ih / 2;
    const int r   = std::min(w, ih) * 45 / 100;
    _canvas.fillSmoothRoundRect(cx - w / 2, top, w, ih, r, _c_eyes);

    // Pupil, kept inside the eye, with a highlight.
    const float pr   = kPupilR * k * e.pupil * std::min(1.0f, h / (kEyeH * ky * 0.6f));
    // The face looks at the viewer: the robot's left (gaze_x < 0) is the
    // screen's right, so the pupils move opposite to the sign on screen.
    const float px   = cx - gx * std::max(0.0f, w / 2.0f - pr - 5.0f * kx);
    const float py   = cy - gy * std::max(0.0f, h / 2.0f - pr - 5.0f * ky);
    // The pupil stays in the eye (and the eye in the visor: the clips intersect).
    int32_t vx, vy, vw, vh;
    _canvas.getClipRect(&vx, &vy, &vw, &vh);
    const int32_t ex0 = std::max<int32_t>(vx, cx - w / 2), ey0 = std::max<int32_t>(vy, top);
    const int32_t ex1 = std::min<int32_t>(vx + vw, cx + w / 2), ey1 = std::min<int32_t>(vy + vh, top + ih);
    _canvas.setClipRect(ex0, ey0, std::max<int32_t>(0, ex1 - ex0), std::max<int32_t>(0, ey1 - ey0));
    _canvas.fillSmoothCircle(static_cast<int>(px), static_cast<int>(py), static_cast<int>(pr), _c_pupils);
    _canvas.fillSmoothCircle(static_cast<int>(px - pr * 0.35f), static_cast<int>(py - pr * 0.35f),
                             std::max(2, static_cast<int>(pr * 0.28f)), _c_eyes);
    _canvas.setClipRect(vx, vy, vw, vh);

    // Upper lid: a slanted cut. tilt > 0 drops the inner corner (angry,
    // focused), tilt < 0 the outer corner (sad).
    const float drop_inner = std::max(0.0f, e.lid_tilt) * h * 0.5f;
    const float drop_outer = std::max(0.0f, -e.lid_tilt) * h * 0.5f;
    if (drop_inner > 1.0f || drop_outer > 1.0f) {
        const int xl = cx - w / 2 - 2, xr = cx + w / 2 + 2;
        const int dl = static_cast<int>(inner_right ? drop_outer : drop_inner);
        const int dr = static_cast<int>(inner_right ? drop_inner : drop_outer);
        _canvas.fillTriangle(xl, top - 2, xr, top - 2, xl, top + dl, _c_face);
        _canvas.fillTriangle(xr, top - 2, xr, top + dr, xl, top + dl, _c_face);
    }

    // Eyelashes: three short strokes at the upper outer corner.
    if (_style.lashes) {
        const float dir = inner_right ? -1.0f : 1.0f;  // outward, away from the nose
        for (int i = 0; i < 3; ++i) {
            const float bx = cx + dir * (w / 2.0f - (6.0f + i * 9.0f) * kx);
            const float by = top + (i == 0 ? 7.0f : (i == 1 ? 2.0f : 0.0f)) * ky;
            _canvas.drawWideLine(bx, by, bx + dir * (9.0f - i) * kx, by - (9.0f - i) * ky, 2.5f * k, _c_features);
        }
    }

    // Lower lid: rises with the squint; near 1 the eye becomes a happy arc.
    if (e.squint > 0.02f) {
        const int ry = static_cast<int>(h * (0.35f + 0.55f * e.squint));
        _canvas.fillEllipse(cx, cy + ih / 2 + static_cast<int>(h * 0.35f), w * 3 / 4, ry, _c_face);
    }
}

// A thick, slightly arched stroke above the eye. raise lifts it; tilt > 0
// drops the inner end (angry), < 0 lifts it (sad, worried).
void FaceEngine::drawBrow(int cx, const face::EyeParams& e, bool inner_right)
{
    const float kx = _kx * _fk, ky = _ky * _fk, k = std::min(_kx, _ky);
    // On the helmet the brows sit on the shell just above the visor (whose top
    // edge is at area y 60); elsewhere above the eye.
    float base         = helmet() ? AY(52.0f) - e.brow_raise * 8.0f * _ky
                                  : FY(kEyeY) - (kEyeH / 2.0f + 16.0f + e.brow_raise * 16.0f) * ky;
    if (!helmet() && _style.hair != HairStyle::None) {
        // Below the hair line (the cap ends ~50 px down, the bangs' tips ~60), never under the hair.
        const float hairline = _style.hair == HairStyle::Bangs ? 62.0f : 52.0f;  // screen y at 100 %
        base = std::max(base, 240.0f + (hairline - 240.0f) * _ky - 4.0f + 3.0f);
    }
    const float half   = kEyeW * 0.45f * kx;
    const float inner  = inner_right ? cx + half : cx - half;
    const float outer  = inner_right ? cx - half : cx + half;
    const float in_y   = base + e.brow_tilt * 11.0f * ky;
    const float out_y  = base - e.brow_tilt * 5.0f * ky;
    const float mid_x  = (inner + outer) / 2.0f;
    const float mid_y  = (in_y + out_y) / 2.0f - 4.0f * ky;  // the arch
    _canvas.drawWideLine(outer, out_y, mid_x, mid_y, 4.5f * k, _c_features);
    _canvas.drawWideLine(mid_x, mid_y, inner, in_y, 4.5f * k, _c_features);
}

// A small, soft nose between the eyes and the mouth.
void FaceEngine::drawNose()
{
    const float ns = static_cast<float>(std::clamp<int>(_style.nose_pct, 50, 250)) / 100.0f;
    const float kx = _kx * _fk * ns, ky = _ky * _fk * ns, k = std::min(kx, ky);
    const int x = static_cast<int>(FX(kNoseX)), y = static_cast<int>(FY(kNoseY));
    auto SX     = [kx](float v) { return static_cast<int>(std::lround(v * kx)); };
    auto SY     = [ky](float v) { return static_cast<int>(std::lround(v * ky)); };
    auto S      = [k](float v) { return static_cast<int>(std::lround(v * k)); };
    switch (_style.nose) {
        case NoseShape::Button:   _canvas.fillSmoothRoundRect(x - SX(8), y - SY(5), SX(16), SY(11), S(5), _c_features); break;
        case NoseShape::Dot:      _canvas.fillSmoothCircle(x, y, std::max(2, S(4)), _c_features); break;
        case NoseShape::Triangle: _canvas.fillTriangle(x, y - SY(10), x - SX(9), y + SY(6), x + SX(9), y + SY(6), _c_features); break;
        case NoseShape::Round:    _canvas.fillSmoothCircle(x, y, S(9), _c_features); break;
        case NoseShape::Natural:  drawNaturalNose(x, y, 1.5f * k); break;  // its shades need room
        case NoseShape::None:
        default:                  break;
    }
}

// A nose shaded in the face's own skin tones (2026-12-12, user: "more realistic"): the
// underside and the nostrils darker, the tip in the skin over it with a highlight, a soft
// shadow down one side of the bridge. On a very dark face, where shades can't be seen,
// the underside takes the features colour: a soft crescent under the tip.
void FaceEngine::drawNaturalNose(int x, int y, float k)
{
    const uint32_t skin = _style.face;
    const uint32_t r = (skin >> 16) & 0xFF, g = (skin >> 8) & 0xFF, b = skin & 0xFF;
    const bool dark  = (r * 299 + g * 587 + b * 114) / 1000 < 60;
    auto shade = [r, g, b](float f) {
        auto c = [f](uint32_t v) { return std::min<uint32_t>(255, static_cast<uint32_t>(static_cast<float>(v) * f)); };
        return lgfx::color565(c(r), c(g), c(b));
    };
    const uint16_t under   = dark ? _c_features : shade(0.80f);
    const uint16_t nostril = dark ? _c_face : shade(0.62f);
    auto P = [x, y, k](float dx, float dy) {
        return std::pair<float, float>{static_cast<float>(x) + dx * k, static_cast<float>(y) + dy * k};
    };
    if (!dark) {
        // The bridge's shadow side: a soft curve from below the eyes down to the tip.
        const uint16_t side = shade(0.90f);
        float px = 0, py = 0;
        for (int i = 0; i <= 5; ++i) {
            const float a  = (-60.0f + 24.0f * static_cast<float>(i)) * 0.0174533f;
            const auto pt  = P(1.0f + 3.0f * std::cos(a), -6.0f + 9.0f * std::sin(a));
            if (i > 0) _canvas.drawWideLine(px, py, pt.first, pt.second, 0.9f * k, side);
            px = pt.first;
            py = pt.second;
        }
    }
    // The underside: a wide soft shape (a capsule) below the tip.
    const auto u0 = P(-4.0f, 2.2f), u1 = P(4.0f, 2.2f);
    _canvas.drawWideLine(u0.first, u0.second, u1.first, u1.second, 3.7f * k, under);
    // The tip over it, in the skin, and its highlight.
    const auto tip = P(0.0f, -1.0f);
    _canvas.fillSmoothCircle(static_cast<int32_t>(std::lround(tip.first)), static_cast<int32_t>(std::lround(tip.second)),
                             std::max<int32_t>(2, static_cast<int32_t>(std::lround(4.7f * k))), _c_face);
    if (!dark) {
        const auto hi = P(-0.8f, -2.2f);
        _canvas.fillSmoothCircle(static_cast<int32_t>(std::lround(hi.first)), static_cast<int32_t>(std::lround(hi.second)),
                                 std::max<int32_t>(1, static_cast<int32_t>(std::lround(1.5f * k))), shade(1.10f));
        // The nostrils: two small dark ovals either side, under the tip.
        for (float side : {-1.0f, 1.0f}) {
            const auto n0 = P(side * 4.1f, 3.4f), n1 = P(side * 2.6f, 3.6f);
            _canvas.drawWideLine(n0.first, n0.second, n1.first, n1.second, 1.0f * k, nostril);
        }
    }
}

// Background, face shape and hair, in screen coordinates. At 100 % the screen
// ends at the top of the head, so hair hangs down from the top edge; a smaller
// face (and its hair) sits on the bottom edge, where the body's neck is.
void FaceEngine::drawBase()
{
    M5Canvas& b = _base;
    const float kx = _kx, ky = _ky, k = std::min(kx, ky);
    auto X  = [kx](float x) { return static_cast<int>(std::lround(160.0f + (x - 160.0f) * kx)); };
    auto Y  = [ky](float y) { return static_cast<int>(std::lround(240.0f + (y - 240.0f) * ky)); };  // bottom-anchored
    auto SX = [kx](float v) { return static_cast<int>(std::lround(v * kx)); };
    auto SY = [ky](float v) { return static_cast<int>(std::lround(v * ky)); };
    auto S  = [k](float v) { return static_cast<int>(std::lround(v * k)); };
    // A full-screen face shrunk below 100 % becomes a rounded face on the background.
    const bool full = _style.shape == FaceShape::Full && !scaled();
    b.fillScreen(full ? _c_face : _c_background);
    switch (_style.shape) {
        case FaceShape::Oval:   b.fillEllipse(X(160), Y(128), SX(150), SY(134), _c_face); break;
        case FaceShape::Round:  b.fillEllipse(X(160), Y(132), SX(150), SY(150), _c_face); break;
        case FaceShape::Square: b.fillSmoothRoundRect(X(14), Y(6), SX(292), SY(262), S(70), _c_face); break;
        case FaceShape::Helmet: drawHelmet(b); break;
        case FaceShape::Full:
        default:
            if (!full) b.fillSmoothRoundRect(X(0), Y(0), SX(320), SY(240), S(40), _c_face);
            break;
    }
    if (_style.hair == HairStyle::None) {
        return;
    }
    // Every style starts with a cap over the top of the head.
    auto cap = [&]() {
        b.fillEllipse(X(160), Y(0), SX(156), SY(46), _c_hair);
        b.drawEllipse(X(160), Y(0), SX(156), SY(46), _c_hair_edge);
    };
    switch (_style.hair) {
        case HairStyle::Short:
            cap();
            break;
        case HairStyle::Bangs:
            cap();
            for (int x = 58; x < 262; x += 24) {  // a fringe across the forehead
                b.fillTriangle(X(x), Y(38), X(x + 24), Y(38), X(x + 12), Y(58), _c_hair);
            }
            break;
        case HairStyle::Long:
            b.fillSmoothRoundRect(X(2), Y(8), SX(46), SY(250), S(22), _c_hair);    // down both sides
            b.fillSmoothRoundRect(X(272), Y(8), SX(46), SY(250), S(22), _c_hair);
            cap();
            break;
        case HairStyle::Bun:
            cap();
            for (int x : {42, 278}) {  // two space buns at the top corners
                b.fillSmoothCircle(X(x), Y(30), S(30), _c_hair);
                b.drawCircle(X(x), Y(30), S(30), _c_hair_edge);
                b.drawCircle(X(x), Y(30), S(18), _c_hair_edge);
            }
            break;
        case HairStyle::Spiky: {
            cap();
            const int tips[] = {60, 48, 66, 44, 62, 50, 64, 46};  // irregular, pointing down
            int i = 0;
            for (int x = 40; x < 280; x += 30, ++i) {
                b.fillTriangle(X(x), Y(34), X(x + 30), Y(34), X(x + 15), Y(tips[i % 8]), _c_hair);
            }
            break;
        }
        case HairStyle::None:
        default:
            break;
    }
}

// The helmet: ear discs with a bolt, the rounded shell, a stripe on top, and the
// visor that holds the eyes and the mouth (in the face colour, so the lids and
// the squint, which paint in the face colour, cut the eyes cleanly).
void FaceEngine::drawHelmet(M5Canvas& b)
{
    const float kx = _kx, ky = _ky, k = std::min(kx, ky);
    auto X  = [kx](float x) { return static_cast<int>(std::lround(160.0f + (x - 160.0f) * kx)); };
    auto Y  = [ky](float y) { return static_cast<int>(std::lround(240.0f + (y - 240.0f) * ky)); };
    auto SX = [kx](float v) { return static_cast<int>(std::lround(v * kx)); };
    auto SY = [ky](float v) { return static_cast<int>(std::lround(v * ky)); };
    auto S  = [k](float v) { return static_cast<int>(std::lround(v * k)); };
    for (int x : {20, 300}) {  // ears, behind the shell's edge
        b.fillEllipse(X(x), Y(132), SX(20), SY(52), _c_shell_edge);
        b.fillEllipse(X(x), Y(132), SX(10), SY(26), _c_accent);
    }
    b.fillSmoothRoundRect(X(26), Y(8), SX(268), SY(250), S(118), _c_shell);  // the shell, round on top
    b.fillSmoothRoundRect(X(122), Y(6), SX(76), SY(30), S(15), _c_accent);   // the stripe on top
    b.fillSmoothRoundRect(X(52), Y(64), SX(216), SY(168), S(72), _c_face);   // the visor
}

void FaceEngine::drawMouth(const face::FaceParams& p)
{
    const float kx = _kx * _fk, ky = _ky * _fk, k = std::min(kx, ky);
    const float mx = FX(kMouthX), my = FY(kMouthY);
    const float w  = kMouthW * kx * p.mouth_width;
    const float s  = p.mouth_smile;
    // Open mouth: a dark oval with a white rim, under the lip line.
    if (p.mouth_open > 0.05f) {
        const int rx = static_cast<int>(w * 0.30f);
        const int ry = static_cast<int>((4 + p.mouth_open * 18.0f) * ky);
        const int oy = static_cast<int>(my + (4 + s * 4.0f) * ky) + ry / 2;
        _canvas.fillEllipse(static_cast<int>(mx), oy, rx, ry, _c_lips);
        _canvas.fillEllipse(static_cast<int>(mx), oy, std::max(1, rx - 3), std::max(1, ry - 3), kMouthIn);
    }
    // Lip line: a parabola; smile > 0 lifts the corners, < 0 drops them.
    constexpr int kSegments = 16;
    float prev_x = 0.0f, prev_y = 0.0f;
    for (int i = 0; i <= kSegments; ++i) {
        const float u = -1.0f + 2.0f * i / kSegments;
        const float x = mx + u * w / 2.0f;
        const float y = my + (s * 14.0f * (1.0f - u * u) - s * 6.0f) * ky;
        if (i > 0) {
            _canvas.drawWideLine(prev_x, prev_y, x, y, (_style.lips_set ? 4.0f : 3.0f) * k, _c_lips);
        }
        prev_x = x;
        prev_y = y;
    }
}
