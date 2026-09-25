#include "BodyLayout.h"

#include <algorithm>
#include <cmath>

namespace body {

namespace {

constexpr float kPi = 3.14159265358979f;

int32_t scale(int32_t v, float f) { return static_cast<int32_t>(static_cast<float>(v) * f + 0.5f); }

Rect clipTo(Rect r, int32_t w, int32_t h)
{
    const int32_t x0 = std::max<int32_t>(r.x, 0);
    const int32_t y0 = std::max<int32_t>(r.y, 0);
    const int32_t x1 = std::min<int32_t>(r.right(), w);
    const int32_t y1 = std::min<int32_t>(r.bottom(), h);
    return {x0, y0, std::max<int32_t>(x1 - x0, 0), std::max<int32_t>(y1 - y0, 0)};
}

}  // namespace

BodyLayout makeLayout(int32_t width, int32_t height)
{
    BodyLayout l;
    l.width    = width;
    l.height   = height;
    l.portrait = height > width;
    l.status   = {0, 0, width, kStatusBarHeight};

    const int32_t top    = kStatusBarHeight;
    const int32_t usable = height - top;
    const int32_t margin = 24;
    if (l.portrait) {
        const int32_t body_h = scale(usable, 0.62f);
        l.body_area = {0, top, width, body_h};
        l.card      = {margin, top + body_h + 12, width - 2 * margin, usable - body_h - 12 - margin};
    } else {
        const int32_t body_w = scale(width, 0.6f);
        l.body_area = {0, top, body_w, usable};
        l.card      = {body_w + 16, top + margin, width - body_w - 16 - margin, usable - 2 * margin};
    }

    const Rect& a       = l.body_area;
    const int32_t tw    = std::min(scale(a.w, 0.42f), scale(a.h, 0.55f));
    const int32_t th    = scale(a.h, 0.70f);
    l.torso             = {a.x + (a.w - tw) / 2, a.y + scale(a.h, 0.15f), tw, th};

    const int32_t inset = scale(tw, 0.08f);
    const int32_t sy    = l.torso.y + scale(th, 0.12f);
    l.shoulder_left     = {l.torso.x + inset, sy};
    l.shoulder_right    = {l.torso.right() - inset, sy};
    l.arm_width         = std::max<int32_t>(12, scale(tw, 0.14f));
    // Long arms look better, but a horizontal arm must stay on screen.
    l.arm_length = std::min(scale(th, 0.62f), l.shoulder_left.x - a.x - l.arm_width / 2 - 4);

    l.heart_center = {l.torso.x + tw / 2, l.torso.y + scale(th, 0.38f)};
    l.heart_radius = std::max<int32_t>(16, scale(tw, 0.16f));

    const int32_t reach = l.arm_length + l.arm_width;
    l.arm_hit_left  = clipTo({l.shoulder_left.x - reach, l.shoulder_left.y - reach, reach, 2 * reach}, width, height);
    l.arm_hit_right = clipTo({l.shoulder_right.x, l.shoulder_right.y - reach, reach, 2 * reach}, width, height);
    return l;
}

Point armEnd(Point shoulder, float angle_deg, int32_t length, bool left)
{
    const float a  = angle_deg * kPi / 180.0f;
    const float dx = static_cast<float>(length) * std::sin(a);
    const float dy = static_cast<float>(length) * std::cos(a);
    const int32_t ix = static_cast<int32_t>(std::lround(dx));
    const int32_t iy = static_cast<int32_t>(std::lround(dy));
    return {left ? shoulder.x - ix : shoulder.x + ix, shoulder.y + iy};
}

Region hitTest(const BodyLayout& l, int32_t x, int32_t y, bool card_visible)
{
    if (card_visible && l.card.contains(x, y)) {
        return Region::Card;
    }
    // The heart is small and the thing people aim for: accept a generous circle.
    const int64_t dx = x - l.heart_center.x;
    const int64_t dy = y - l.heart_center.y;
    const int64_t r  = l.heart_radius + l.heart_radius / 2;
    if (dx * dx + dy * dy <= r * r) {
        return Region::Heart;
    }
    if (l.torso.contains(x, y)) {
        return Region::Torso;
    }
    if (l.arm_hit_left.contains(x, y)) {
        return Region::ArmLeft;
    }
    if (l.arm_hit_right.contains(x, y)) {
        return Region::ArmRight;
    }
    return Region::None;
}

}  // namespace body
