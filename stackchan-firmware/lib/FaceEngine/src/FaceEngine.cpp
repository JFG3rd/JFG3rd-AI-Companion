#include "FaceEngine.h"

#include <esp_log.h>
#include <esp_timer.h>

#include <algorithm>
#include <cmath>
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

bool FaceEngine::begin(M5GFX& display)
{
    _display = &display;
    setStyle(_style);  // the default palette until the app loads the saved one
    _canvas.setColorDepth(16);
    _canvas.setPsram(false);
    _ok = _canvas.createSprite(kAreaW, kAreaH) != nullptr;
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
    const int32_t key[16] = {
        q(p.left.open * (1.0f - closure), 0.01f), q(p.right.open * (1.0f - closure), 0.01f),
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
    const bool plain = !_base_ok || (_style.shape == FaceShape::Full && _style.hair == HairStyle::None);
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
    // the right, next to the nose.
    drawEye(kEyeLeftX, kEyeY, p.left, p.gaze_x, p.gaze_y, closure, true);
    drawEye(kEyeRightX, kEyeY, p.right, p.gaze_x, p.gaze_y, closure, false);
    if (_style.brows) {
        drawBrow(kEyeLeftX, p.left, true);
        drawBrow(kEyeRightX, p.right, false);
    }
    drawNose();
    drawMouth(p);
    _canvas.pushSprite(_display, kAreaX, kAreaY);
    _last_frame_us = static_cast<uint32_t>(esp_timer_get_time() - t0);
    return true;
}

void FaceEngine::drawEye(int cx, int cy, const face::EyeParams& e, float gx, float gy, float closure,
                         bool inner_right)
{
    const float h = kEyeH * e.open * (1.0f - closure);
    const int w   = kEyeW;
    if (h < 7.0f) {
        // Shut: a soft line, curved down a little like a closed eyelid.
        _canvas.drawWideLine(cx - w / 2 + 8, cy, cx, cy + 4, 3.0f, _c_features);
        _canvas.drawWideLine(cx, cy + 4, cx + w / 2 - 8, cy, 3.0f, _c_features);
        return;
    }
    const int ih  = static_cast<int>(h);
    const int top = cy - ih / 2;
    const int r   = std::min(w, ih) * 45 / 100;
    _canvas.fillSmoothRoundRect(cx - w / 2, top, w, ih, r, _c_eyes);

    // Pupil, kept inside the eye, with a highlight.
    const float pr   = kPupilR * e.pupil * std::min(1.0f, h / (kEyeH * 0.6f));
    // The face looks at the viewer: the robot's left (gaze_x < 0) is the
    // screen's right, so the pupils move opposite to the sign on screen.
    const float px   = cx - gx * (w / 2.0f - pr - 5.0f);
    const float py   = cy - gy * std::max(0.0f, h / 2.0f - pr - 5.0f);
    _canvas.setClipRect(cx - w / 2, top, w, ih);
    _canvas.fillSmoothCircle(static_cast<int>(px), static_cast<int>(py), static_cast<int>(pr), _c_pupils);
    _canvas.fillSmoothCircle(static_cast<int>(px - pr * 0.35f), static_cast<int>(py - pr * 0.35f),
                             std::max(2, static_cast<int>(pr * 0.28f)), _c_eyes);
    _canvas.clearClipRect();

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
        for (int k = 0; k < 3; ++k) {
            const float bx = cx + dir * (w / 2.0f - 6.0f - k * 9.0f);
            const float by = top + (k == 0 ? 7.0f : (k == 1 ? 2.0f : 0.0f));
            _canvas.drawWideLine(bx, by, bx + dir * (9.0f - k), by - 9.0f + k, 2.5f, _c_features);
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
    const float base   = kEyeY - kEyeH / 2.0f - 16.0f - e.brow_raise * 16.0f;
    const float half   = kEyeW * 0.45f;
    const float inner  = inner_right ? cx + half : cx - half;
    const float outer  = inner_right ? cx - half : cx + half;
    const float in_y   = base + e.brow_tilt * 11.0f;
    const float out_y  = base - e.brow_tilt * 5.0f;
    const float mid_x  = (inner + outer) / 2.0f;
    const float mid_y  = (in_y + out_y) / 2.0f - 4.0f;  // the arch
    _canvas.drawWideLine(outer, out_y, mid_x, mid_y, 4.5f, _c_features);
    _canvas.drawWideLine(mid_x, mid_y, inner, in_y, 4.5f, _c_features);
}

// A small, soft nose between the eyes and the mouth.
void FaceEngine::drawNose()
{
    const int x = kNoseX, y = kNoseY;
    switch (_style.nose) {
        case NoseShape::Button:   _canvas.fillSmoothRoundRect(x - 8, y - 5, 16, 11, 5, _c_features); break;
        case NoseShape::Dot:      _canvas.fillSmoothCircle(x, y, 4, _c_features); break;
        case NoseShape::Triangle: _canvas.fillTriangle(x, y - 10, x - 9, y + 6, x + 9, y + 6, _c_features); break;
        case NoseShape::Round:    _canvas.fillSmoothCircle(x, y, 9, _c_features); break;
        case NoseShape::None:
        default:                  break;
    }
}

// Background, face shape and hair, in screen coordinates. The screen ends at
// the top of the head, so hair can only hang down from the top edge.
void FaceEngine::drawBase()
{
    M5Canvas& b = _base;
    b.fillScreen(_style.shape == FaceShape::Full ? _c_face : _c_background);
    switch (_style.shape) {
        case FaceShape::Oval:   b.fillEllipse(160, 128, 150, 134, _c_face); break;
        case FaceShape::Round:  b.fillCircle(160, 132, 150, _c_face); break;
        case FaceShape::Square: b.fillSmoothRoundRect(14, 6, 292, 262, 70, _c_face); break;
        case FaceShape::Full:
        default:                break;
    }
    if (_style.hair == HairStyle::None) {
        return;
    }
    // Every style starts with a cap over the top of the head.
    auto cap = [&]() {
        b.fillEllipse(160, 0, 156, 46, _c_hair);
        b.drawEllipse(160, 0, 156, 46, _c_hair_edge);
    };
    switch (_style.hair) {
        case HairStyle::Short:
            cap();
            break;
        case HairStyle::Bangs:
            cap();
            for (int x = 58; x < 262; x += 24) {  // a fringe across the forehead
                b.fillTriangle(x, 38, x + 24, 38, x + 12, 58, _c_hair);
            }
            break;
        case HairStyle::Long:
            b.fillSmoothRoundRect(2, 8, 46, 250, 22, _c_hair);    // down both sides
            b.fillSmoothRoundRect(272, 8, 46, 250, 22, _c_hair);
            cap();
            break;
        case HairStyle::Bun:
            cap();
            for (int x : {42, 278}) {  // two space buns at the top corners
                b.fillSmoothCircle(x, 30, 30, _c_hair);
                b.drawCircle(x, 30, 30, _c_hair_edge);
                b.drawCircle(x, 30, 18, _c_hair_edge);
            }
            break;
        case HairStyle::Spiky: {
            cap();
            const int tips[] = {60, 48, 66, 44, 62, 50, 64, 46};  // irregular, pointing down
            int i = 0;
            for (int x = 40; x < 280; x += 30, ++i) {
                b.fillTriangle(x, 34, x + 30, 34, x + 15, tips[i % 8], _c_hair);
            }
            break;
        }
        case HairStyle::None:
        default:
            break;
    }
}

void FaceEngine::drawMouth(const face::FaceParams& p)
{
    const float w = kMouthW * p.mouth_width;
    const float s = p.mouth_smile;
    // Open mouth: a dark oval with a white rim, under the lip line.
    if (p.mouth_open > 0.05f) {
        const int rx = static_cast<int>(w * 0.30f);
        const int ry = static_cast<int>(4 + p.mouth_open * 18.0f);
        const int oy = kMouthY + 4 + static_cast<int>(s * 4.0f) + ry / 2;
        _canvas.fillEllipse(kMouthX, oy, rx, ry, _c_lips);
        _canvas.fillEllipse(kMouthX, oy, std::max(1, rx - 3), std::max(1, ry - 3), kMouthIn);
    }
    // Lip line: a parabola; smile > 0 lifts the corners, < 0 drops them.
    constexpr int kSegments = 16;
    float prev_x = 0.0f, prev_y = 0.0f;
    for (int i = 0; i <= kSegments; ++i) {
        const float u = -1.0f + 2.0f * i / kSegments;
        const float x = kMouthX + u * w / 2.0f;
        const float y = kMouthY + s * 14.0f * (1.0f - u * u) - s * 6.0f;
        if (i > 0) {
            _canvas.drawWideLine(prev_x, prev_y, x, y, _style.lips_set ? 4.0f : 3.0f, _c_lips);
        }
        prev_x = x;
        prev_y = y;
    }
}
