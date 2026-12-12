#include "BodyLayout.h"

#include <algorithm>
#include <cmath>

namespace body {

namespace {

constexpr float kPi = 3.14159265358979f;

int32_t scale(int32_t v, float f) { return static_cast<int32_t>(static_cast<float>(v) * f + 0.5f); }

// Squared distance from p to the segment a-b.
float distSq(Point p, Point a, Point b)
{
    const float abx = static_cast<float>(b.x - a.x), aby = static_cast<float>(b.y - a.y);
    const float apx = static_cast<float>(p.x - a.x), apy = static_cast<float>(p.y - a.y);
    const float len = abx * abx + aby * aby;
    float t = len > 0.0f ? (apx * abx + apy * aby) / len : 0.0f;
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    const float dx = apx - t * abx, dy = apy - t * aby;
    return dx * dx + dy * dy;
}

}  // namespace

BodyLayout makeLayout(int32_t width, int32_t height, float figure_scale, int32_t shift_px, const BodyShape& shape)
{
    figure_scale = figure_scale < 0.5f ? 0.5f : (figure_scale > 1.2f ? 1.2f : figure_scale);
    BodyLayout l;
    l.width    = width;
    l.height   = height;
    l.portrait = height > width;
    // Status bar along the bottom edge; the figure and the card use the rest.
    l.status   = {0, height - kStatusBarHeight, width, kStatusBarHeight};
    l.menu_button = {width - kMenuButtonW, l.status.y, kMenuButtonW, kStatusBarHeight};
    l.talk_button = {l.menu_button.x - kButtonGap - kTalkButtonW, l.status.y, kTalkButtonW, kStatusBarHeight};

    const int32_t usable = height - kStatusBarHeight;
    const int32_t margin = 16;
    l.card_full          = {margin, margin, width - 2 * margin, usable - 2 * margin};

    // Proportions. Arms are sized first: the body is placed so that a
    // horizontal arm just fits, which puts it as far left (landscape) as it
    // can go without clipping an arm.
    const int32_t area_h = l.portrait ? scale(usable, 0.62f) : usable;
    // The neck stays where it is at 100 % (the real head sits on it); the
    // figure scale (body_style "scale") grows or shrinks the body around it.
    const int32_t tw1    = l.portrait ? scale(width, 0.36f) : scale(width, 0.21f);
    const int32_t arm1   = scale(area_h, 0.36f);
    const int32_t aw1    = std::max<int32_t>(14, scale(tw1, 0.16f));
    // Landscape: shift_px further left than where a horizontal left arm just fits, so the neck sits
    // under the real head (user, 2026-12-03: 26 mm, a slider on the panel); an arm raised sideways may
    // then leave the screen on the left. The torso (at its widest, 110 %) always stays on the screen.
    const int32_t arm_fit = margin + arm1 + aw1 / 2 + (aw1 / 2 - 2) + tw1 / 2;
    const int32_t neck_min = margin + scale(tw1, 1.1f) / 2;
    const int32_t neck_cx = l.portrait ? width / 2 : std::max(neck_min, arm_fit - std::max<int32_t>(0, shift_px));
    // Taller than 100 % would push the shoes under the status bar: above 100 % only the width grows.
    const int32_t fig_h  = scale(area_h, figure_scale < 1.0f ? figure_scale : 1.0f);
    const int32_t tw0    = scale(tw1, figure_scale);  // the arms and the neck keep this width
    // The torso a little thinner than the arms and the neck are sized for (user, 2026-12-12).
    auto clampf = [](float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); };
    const int32_t tw     = scale(tw0, kTorsoSlim * clampf(shape.torso_width, 0.8f, 1.2f));
    const int32_t neck_h = std::max<int32_t>(16, scale(fig_h, 0.06f));
    const int32_t shoe_h = std::max<int32_t>(14, scale(fig_h, 0.035f));
    // The torso (shirt + hips) and the legs below it: their lengths add (user, 2026-12-12), the feet
    // may go down behind a caption (it is drawn over them); only the status bar stops them: there
    // the legs give way, the torso keeps its length.
    const float th0  = static_cast<float>(fig_h) * 0.58f;
    const float leg0 = static_cast<float>(fig_h) * 0.92f - static_cast<float>(shoe_h) - th0 + 8.0f;  // 8: under the hips
    const float th_f = th0 * clampf(shape.torso_length, 0.8f, 1.2f);
    float leg_f      = leg0 * clampf(shape.leg_length, 0.8f, 1.2f);
    const float floor_y = static_cast<float>(area_h - 2);  // the feet's lowest bottom edge
    const float feet    = static_cast<float>(neck_h) + th_f - 8.0f + leg_f + static_cast<float>(shoe_h);
    if (feet > floor_y) leg_f = std::max(leg0 * 0.5f, leg_f - (feet - floor_y));
    const int32_t th = static_cast<int32_t>(th_f + 0.5f);
    l.arm_width          = std::max<int32_t>(14, scale(tw0, 0.16f));
    // The shoulder joint sits just inside the torso's edge (2026-12-12: outside it the
    // arms looked cut off and pinned back on); a hanging arm still shows beside the body.
    const int32_t out    = -(l.arm_width / 8);
    l.arm_length         = scale(fig_h, 0.36f);

    const int32_t torso_x = neck_cx - tw / 2;
    if (l.portrait) {
        // Portrait is narrow: shorten the arms until a horizontal one fits.
        l.arm_length = std::min(l.arm_length, torso_x - out - l.arm_width / 2 - margin);
    }
    l.torso = {torso_x, neck_h, tw, th};
    l.neck  = {neck_cx - tw0 / 6, 0, tw0 / 3, neck_h + 4};  // overlaps the torso's rounded top

    // Shirt on top, pants from the hips down: two legs and sneakers below.
    const int32_t shirt_h = scale(th, 0.62f);
    l.shirt               = {torso_x, neck_h, tw, shirt_h};
    l.hips                = {torso_x, neck_h + shirt_h, tw, th - shirt_h};
    const int32_t belt_h  = std::max<int32_t>(8, scale(th, 0.04f));
    l.belt                = {torso_x, l.hips.y - belt_h / 2, tw, belt_h};
    const int32_t leg_in  = scale(tw, 0.08f);
    // 0.32 of the torso (0.36 until 2026-12-12, user: thinner legs), never so wide that the legs touch.
    const int32_t leg_w   = std::min(scale(tw, 0.32f * clampf(shape.leg_width, 0.7f, 1.3f)), tw / 2 - leg_in - 2);
    const int32_t leg_top = l.torso.bottom() - 8;  // tucked under the hips
    const int32_t leg_bot = leg_top + static_cast<int32_t>(leg_f + 0.5f);
    l.leg_left            = {torso_x + leg_in, leg_top, leg_w, leg_bot - leg_top};
    l.leg_right           = {l.torso.right() - leg_in - leg_w, leg_top, leg_w, leg_bot - leg_top};
    const int32_t shoe_w  = scale(leg_w, 1.4f);
    l.shoe_left           = {l.leg_left.right() - shoe_w, leg_bot, shoe_w, shoe_h};   // toes point outward
    l.shoe_right          = {l.leg_right.x, leg_bot, shoe_w, shoe_h};

    // Shoulders sit at the torso's outer edge, so a hanging arm shows beside
    // the body instead of disappearing behind it.
    const int32_t sy = l.torso.y + scale(shirt_h, 0.17f);
    l.shoulder_left  = {l.torso.x - out, sy};
    l.shoulder_right = {l.torso.right() + out, sy};

    l.heart_center = {l.torso.x + tw / 2, l.torso.y + scale(shirt_h, 0.5f)};
    l.heart_radius = std::max<int32_t>(16, scale(tw, 0.17f));

    if (l.portrait) {
        l.body_area = {0, 0, width, area_h};
        l.card      = {margin, area_h + 8, width - 2 * margin, usable - area_h - 8 - margin};
        l.caption   = {margin, area_h - kCaptionMaxH, width - 2 * margin, kCaptionMaxH};  // under the figure
    } else {
        // The card starts clear of the right hand in any resting pose (arm up
        // to ~40 degrees); a raised arm may pass under a shown card.
        const int32_t rest_reach = static_cast<int32_t>(static_cast<float>(l.arm_length) * 0.65f);
        const int32_t card_x     = l.shoulder_right.x + rest_reach + l.arm_width / 2 + margin;
        l.body_area = {0, 0, card_x, usable};
        l.card      = {card_x, margin, width - card_x - margin, usable - 2 * margin};
        l.caption   = {margin / 2, usable - 6 - kCaptionMaxH, card_x - margin, kCaptionMaxH};  // the figure's column
    }
    return l;
}

bool menuHit(const BodyLayout& l, int32_t x, int32_t y)
{
    const Rect& b = l.menu_button;
    return Rect{b.x, b.y - kMenuHitSlackUp, b.w, b.h + kMenuHitSlackUp}.contains(x, y);
}

bool talkHit(const BodyLayout& l, int32_t x, int32_t y)
{
    const Rect& b = l.talk_button;
    return Rect{b.x, b.y - kMenuHitSlackUp, b.w, b.h + kMenuHitSlackUp}.contains(x, y);
}

int promptButtons(const Rect& card, int n, Rect out[kMaxPromptButtons])
{
    n = n < 0 ? 0 : (n > kMaxPromptButtons ? kMaxPromptButtons : n);
    if (n == 0) return 0;
    const int32_t inner = card.w - 2 * kPromptPad;
    const int32_t w     = (inner - (n - 1) * kPromptGap) / n;
    const int32_t y     = card.y + card.h - kPromptPad - kPromptButtonH;
    for (int i = 0; i < n; ++i) {
        out[i] = Rect{card.x + kPromptPad + i * (w + kPromptGap), y, w, kPromptButtonH};
    }
    return n;
}

int promptButtonAt(const Rect& card, int n, int32_t x, int32_t y)
{
    Rect r[kMaxPromptButtons];
    const int count = promptButtons(card, n, r);
    for (int i = 0; i < count; ++i) {
        // A little slack around each button: fingers are bigger than the gap.
        const Rect hit{r[i].x - kPromptGap / 2, r[i].y - 8, r[i].w + kPromptGap, r[i].h + 16};
        if (hit.contains(x, y)) return i;
    }
    return -1;
}

bool cardFits(const Rect& card, size_t title_bytes, size_t text_bytes)
{
    // Montserrat 24: ~13 px average advance, ~30 px per line with spacing.
    constexpr int32_t kCharW = 13, kLineH = 30, kPad = 20, kTitleGap = 12;
    const int32_t cols  = (card.w - 2 * kPad) / kCharW;
    int32_t lines       = (card.h - 2 * kPad) / kLineH;
    if (title_bytes > 0) {
        lines -= 1 + (static_cast<int32_t>(title_bytes) / std::max<int32_t>(cols, 1)) + kTitleGap / kLineH;
    }
    if (cols <= 0 || lines <= 0) {
        return false;
    }
    // 75 %: word wrapping wastes line ends, and UTF-8 is not one byte per glyph.
    return static_cast<int64_t>(text_bytes) * 4 <= static_cast<int64_t>(cols) * lines * 3;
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

ArmJoints armJoints(Point shoulder, float shoulder_deg, float elbow_deg, int32_t length, bool left)
{
    const float up = static_cast<float>(length) * kUpperArmShare, fore = static_cast<float>(length) - up;
    const float a1 = shoulder_deg * kPi / 180.0f, a2 = (shoulder_deg + elbow_deg) * kPi / 180.0f;
    const float sx = left ? -1.0f : 1.0f;
    const float ex = up * std::sin(a1), ey = up * std::cos(a1);
    const float hx = ex + fore * std::sin(a2), hy = ey + fore * std::cos(a2);
    return {{shoulder.x + static_cast<int32_t>(std::lround(sx * ex)), shoulder.y + static_cast<int32_t>(std::lround(ey))},
            {shoulder.x + static_cast<int32_t>(std::lround(sx * hx)), shoulder.y + static_cast<int32_t>(std::lround(hy))}};
}

Region hitTest(const BodyLayout& l, int32_t x, int32_t y, const Rect* card, float arm_left_deg,
               float arm_right_deg, float elbow_left_deg, float elbow_right_deg)
{
    if (card && card->contains(x, y)) {
        return Region::Card;
    }
    // The heart is small and the thing people aim for: accept a generous circle.
    const int64_t dx = x - l.heart_center.x;
    const int64_t dy = y - l.heart_center.y;
    const int64_t r  = l.heart_radius + l.heart_radius / 2;
    if (dx * dx + dy * dy <= r * r) {
        return Region::Heart;
    }
    if (l.torso.contains(x, y) || l.leg_left.contains(x, y) || l.leg_right.contains(x, y) ||
        l.shoe_left.contains(x, y) || l.shoe_right.contains(x, y)) {
        return Region::Torso;  // shirt, pants, legs and shoes are all "torso" in the protocol
    }
    // Fingers are wide and arms move: accept one arm width around the drawn line.
    const float r2 = static_cast<float>(l.arm_width) * static_cast<float>(l.arm_width);
    const Point p{x, y};
    const ArmJoints jl = armJoints(l.shoulder_left, arm_left_deg, elbow_left_deg, l.arm_length, true);
    if (distSq(p, l.shoulder_left, jl.elbow) <= r2 || distSq(p, jl.elbow, jl.hand) <= r2) {
        return Region::ArmLeft;
    }
    const ArmJoints jr = armJoints(l.shoulder_right, arm_right_deg, elbow_right_deg, l.arm_length, false);
    if (distSq(p, l.shoulder_right, jr.elbow) <= r2 || distSq(p, jr.elbow, jr.hand) <= r2) {
        return Region::ArmRight;
    }
    return Region::None;
}

}  // namespace body
