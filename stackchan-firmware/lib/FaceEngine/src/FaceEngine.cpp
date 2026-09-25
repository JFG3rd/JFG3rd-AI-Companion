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
constexpr int kAreaX = 40;   // sprite origin on the screen
constexpr int kAreaY = 30;
constexpr int kAreaW = 240;
constexpr int kAreaH = 210;

// Layout in sprite coordinates (screen position minus kAreaX / kAreaY): on the
// 320x240 screen the eyes sit at x 98 / 222, y 100, and the mouth at 160, 192.
constexpr int kEyeW      = 78;   // eye width
constexpr int kEyeH      = 96;   // eye height at open = 1
constexpr int kEyeY      = 100 - kAreaY;
constexpr int kEyeLeftX  = 98 - kAreaX;
constexpr int kEyeRightX = 222 - kAreaX;
constexpr int kPupilR    = 20;
constexpr int kMouthX    = 160 - kAreaX;
constexpr int kMouthY    = 192 - kAreaY;
constexpr int kMouthW    = 90;

constexpr uint16_t kBg        = TFT_BLACK;
constexpr uint16_t kEye       = TFT_WHITE;
constexpr uint16_t kPupil     = 0x10A2;  // very dark blue
constexpr uint16_t kMouthIn   = 0x7000;  // dark red

int q(float v, float step) { return static_cast<int>(std::lround(v / step)); }

}  // namespace

bool FaceEngine::begin(M5GFX& display)
{
    _display = &display;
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
    return _ok;
}

bool FaceEngine::render(const face::FaceParams& p, float closure, bool force)
{
    if (!_ok) {
        return false;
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
        0, 0, 0,
    };
    if (!force && _have_key && std::memcmp(key, _key, sizeof(key)) == 0) {
        return false;
    }
    std::memcpy(_key, key, sizeof(key));
    _have_key = true;

    const int64_t t0 = esp_timer_get_time();
    if (force) {
        _display->fillScreen(kBg);  // clear what another screen left outside the face area
    }
    _canvas.fillScreen(kBg);
    // The screen's left eye is the robot's right eye: its inner corner is on
    // the right, next to the nose.
    drawEye(kEyeLeftX, kEyeY, p.left, p.gaze_x, p.gaze_y, closure, true);
    drawEye(kEyeRightX, kEyeY, p.right, p.gaze_x, p.gaze_y, closure, false);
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
        _canvas.drawWideLine(cx - w / 2 + 8, cy, cx, cy + 4, 3.0f, kEye);
        _canvas.drawWideLine(cx, cy + 4, cx + w / 2 - 8, cy, 3.0f, kEye);
        return;
    }
    const int ih  = static_cast<int>(h);
    const int top = cy - ih / 2;
    const int r   = std::min(w, ih) * 45 / 100;
    _canvas.fillSmoothRoundRect(cx - w / 2, top, w, ih, r, kEye);

    // Pupil, kept inside the eye, with a highlight.
    const float pr   = kPupilR * e.pupil * std::min(1.0f, h / (kEyeH * 0.6f));
    // The face looks at the viewer: the robot's left (gaze_x < 0) is the
    // screen's right, so the pupils move opposite to the sign on screen.
    const float px   = cx - gx * (w / 2.0f - pr - 5.0f);
    const float py   = cy - gy * std::max(0.0f, h / 2.0f - pr - 5.0f);
    _canvas.setClipRect(cx - w / 2, top, w, ih);
    _canvas.fillSmoothCircle(static_cast<int>(px), static_cast<int>(py), static_cast<int>(pr), kPupil);
    _canvas.fillSmoothCircle(static_cast<int>(px - pr * 0.35f), static_cast<int>(py - pr * 0.35f),
                             std::max(2, static_cast<int>(pr * 0.28f)), kEye);
    _canvas.clearClipRect();

    // Upper lid: a slanted cut. tilt > 0 drops the inner corner (angry,
    // focused), tilt < 0 the outer corner (sad).
    const float drop_inner = std::max(0.0f, e.lid_tilt) * h * 0.5f;
    const float drop_outer = std::max(0.0f, -e.lid_tilt) * h * 0.5f;
    if (drop_inner > 1.0f || drop_outer > 1.0f) {
        const int xl = cx - w / 2 - 2, xr = cx + w / 2 + 2;
        const int dl = static_cast<int>(inner_right ? drop_outer : drop_inner);
        const int dr = static_cast<int>(inner_right ? drop_inner : drop_outer);
        _canvas.fillTriangle(xl, top - 2, xr, top - 2, xl, top + dl, kBg);
        _canvas.fillTriangle(xr, top - 2, xr, top + dr, xl, top + dl, kBg);
    }

    // Lower lid: rises with the squint; near 1 the eye becomes a happy arc.
    if (e.squint > 0.02f) {
        const int ry = static_cast<int>(h * (0.35f + 0.55f * e.squint));
        _canvas.fillEllipse(cx, cy + ih / 2 + static_cast<int>(h * 0.35f), w * 3 / 4, ry, kBg);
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
        _canvas.fillEllipse(kMouthX, oy, rx, ry, kEye);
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
            _canvas.drawWideLine(prev_x, prev_y, x, y, 3.0f, kEye);
        }
        prev_x = x;
        prev_y = y;
    }
}
