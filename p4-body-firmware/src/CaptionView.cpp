#include "CaptionView.h"

#include "BodyFonts.h"

#include <algorithm>
#include <cstdio>

namespace {
constexpr int32_t kPad       = 10;
constexpr int32_t kBorder    = 3;
constexpr int32_t kTail      = 24;  // the diamond's side
const lv_font_t* const kFont = &body_font_24;

void plainObj(lv_obj_t* o)
{
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);  // touches go to the body underneath
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
}

void boxStyle(lv_obj_t* o, uint32_t bg, lv_opa_t opa, int32_t border, int32_t radius)
{
    lv_obj_set_style_bg_color(o, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(o, opa, 0);
    lv_obj_set_style_border_color(o, lv_color_hex(0x000000), 0);
    lv_obj_set_style_border_width(o, border, 0);
    lv_obj_set_style_radius(o, radius, 0);
}
}  // namespace

void CaptionView::create(lv_obj_t* screen, const body::BodyLayout& layout)
{
    _area     = layout.caption;
    _center_x = layout.neck.x + layout.neck.w / 2;

    _tail = lv_obj_create(screen);  // first: drawn behind the bubble
    plainObj(_tail);
    lv_obj_set_size(_tail, kTail, kTail);
    lv_obj_set_style_transform_pivot_x(_tail, kTail / 2, 0);
    lv_obj_set_style_transform_pivot_y(_tail, kTail / 2, 0);
    lv_obj_set_style_transform_rotation(_tail, 450, 0);  // 45 degrees: a diamond
    boxStyle(_tail, 0xFFFFFF, LV_OPA_COVER, kBorder, 0);
    lv_obj_add_flag(_tail, LV_OBJ_FLAG_HIDDEN);

    _box = lv_obj_create(screen);
    plainObj(_box);
    lv_obj_set_style_pad_all(_box, kPad, 0);
    _label = lv_label_create(_box);
    lv_obj_set_style_text_font(_label, kFont, 0);
    lv_obj_set_style_text_align(_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(_label, "");
    lv_obj_add_flag(_box, LV_OBJ_FLAG_HIDDEN);
    _shown = false;
}

void CaptionView::show(const char* text, bool you, bool comic)
{
    if (_box == nullptr) return;
    static char buf[240];
    std::snprintf(buf, sizeof(buf), you ? "You: %s" : "%s", text);

    if (!comic) {
        boxStyle(_box, 0x000000, LV_OPA_70, 0, 10);
        lv_obj_set_style_text_color(_label, lv_color_hex(you ? 0x8FD3FF : 0xFFFFFF), 0);
    } else if (you) {
        boxStyle(_box, 0xFFF3B0, LV_OPA_COVER, kBorder, 4);  // a narration box
        lv_obj_set_style_text_color(_label, lv_color_hex(0x000000), 0);
    } else {
        boxStyle(_box, 0xFFFFFF, LV_OPA_COVER, kBorder, 20);  // a speech bubble
        lv_obj_set_style_text_color(_label, lv_color_hex(0x000000), 0);
    }

    // As wide as the text needs (wrapped at the widest the area allows), centred under the figure.
    const int32_t inset  = kPad + (comic ? kBorder : 0);
    const int32_t max_w  = _area.w - 2 * inset;
    const int32_t max_h  = _area.h - 2 * inset;
    lv_point_t size;
    lv_text_get_size(&size, buf, kFont, 0, 0, max_w, LV_TEXT_FLAG_NONE);
    const int32_t text_w = std::min<int32_t>(size.x + 2, max_w);
    lv_label_set_long_mode(_label, LV_LABEL_LONG_WRAP);
    lv_obj_set_size(_label, text_w, LV_SIZE_CONTENT);
    lv_label_set_text(_label, buf);
    lv_obj_update_layout(_label);
    if (lv_obj_get_height(_label) > max_h) {  // too long: the first lines and "..."
        lv_obj_set_height(_label, max_h);
        lv_label_set_long_mode(_label, LV_LABEL_LONG_DOT);
    }
    lv_obj_set_size(_box, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_remove_flag(_box, LV_OBJ_FLAG_HIDDEN);
    lv_obj_update_layout(_box);
    const int32_t w = lv_obj_get_width(_box);
    const int32_t h = lv_obj_get_height(_box);
    const int32_t x = std::clamp<int32_t>(_center_x - w / 2, _area.x, std::max(_area.x, _area.right() - w));
    const int32_t y = _area.bottom() - h;
    lv_obj_set_pos(_box, x, y);

    if (comic && !you) {  // the tail: the diamond's upper half above the bubble, toward the robot
        const int32_t tx = std::clamp<int32_t>(_center_x, x + 30, x + w - 30);
        lv_obj_set_pos(_tail, tx - kTail / 2, y - kTail / 2 + kBorder);
        lv_obj_remove_flag(_tail, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(_tail);
    } else {
        lv_obj_add_flag(_tail, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_move_foreground(_box);  // over the tail's lower half
    _shown = true;
}

void CaptionView::hide()
{
    if (_box == nullptr || !_shown) return;
    lv_obj_add_flag(_box, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(_tail, LV_OBJ_FLAG_HIDDEN);
    _shown = false;
}
