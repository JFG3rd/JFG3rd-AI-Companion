#include "CardView.h"

#include "BodyFonts.h"

void CardView::create(lv_obj_t* screen)
{
    _panel = lv_obj_create(screen);
    lv_obj_remove_style_all(_panel);
    lv_obj_set_style_bg_opa(_panel, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(_panel, lv_color_hex(0x1C2530), 0);
    lv_obj_set_style_radius(_panel, 16, 0);
    lv_obj_set_style_border_width(_panel, 2, 0);
    lv_obj_set_style_border_color(_panel, lv_color_hex(0x4A90D9), 0);
    lv_obj_set_style_pad_all(_panel, 20, 0);
    lv_obj_set_style_pad_row(_panel, 12, 0);
    lv_obj_set_flex_flow(_panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_clickable(_panel, false);  // the screen hit-tests touches
    lv_obj_set_scrollable(_panel, false);

    _title = lv_label_create(_panel);
    lv_obj_set_width(_title, LV_PCT(100));
    lv_label_set_long_mode(_title, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(_title, &body_font_24, 0);
    lv_obj_set_style_text_color(_title, lv_color_hex(0xFFFFFF), 0);

    _text = lv_label_create(_panel);
    lv_obj_set_width(_text, LV_PCT(100));
    lv_label_set_long_mode(_text, LV_LABEL_LONG_WRAP);
    // 24 px: readable across a room. body::cardFits() assumes this font.
    lv_obj_set_style_text_font(_text, &body_font_24, 0);
    lv_obj_set_style_text_color(_text, lv_color_hex(0xDFE6EE), 0);
    lv_obj_set_style_text_line_space(_text, 4, 0);

    // A card the Pi drew: shown instead of the panel.
    _image = lv_image_create(screen);
    lv_obj_set_clickable(_image, false);  // the screen hit-tests touches
    lv_obj_set_hidden(_image, true);
    lv_obj_set_style_outline_color(_image, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_outline_width(_image, 0, 0);

    // The viewfinder's countdown, over the image.
    _overlay = lv_label_create(_image);
    lv_obj_set_style_text_font(_overlay, &body_font_48, 0);
    lv_obj_set_style_text_color(_overlay, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_bg_color(_overlay, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(_overlay, LV_OPA_50, 0);
    lv_obj_set_style_radius(_overlay, 40, 0);
    lv_obj_set_style_pad_hor(_overlay, 28, 0);
    lv_obj_set_style_pad_ver(_overlay, 8, 0);
    lv_obj_center(_overlay);
    lv_obj_set_hidden(_overlay, true);

    // Buttons are screen children above the panel, at the rects the app hit-tests.
    for (int i = 0; i < body::kMaxPromptButtons; ++i) {
        lv_obj_t* b = lv_obj_create(screen);
        lv_obj_remove_style_all(b);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(b, 14, 0);
        lv_obj_set_style_border_width(b, 2, 0);
        lv_obj_set_style_border_color(b, lv_color_hex(0x4A90D9), 0);
        lv_obj_set_clickable(b, false);  // the screen hit-tests touches
        lv_obj_set_scrollable(b, false);
        lv_obj_t* label = lv_label_create(b);
        lv_obj_set_style_text_font(label, &body_font_24, 0);
        lv_obj_set_style_text_color(label, lv_color_hex(0xFFFFFF), 0);
        lv_obj_center(label);
        _buttons[i]       = b;
        _button_labels[i] = label;
    }
    hide();
}

void CardView::show(const char* title, const char* text, const body::Rect& where, const char* const* labels, int n,
                    int pressed)
{
    lv_obj_set_pos(_panel, where.x, where.y);
    lv_obj_set_size(_panel, where.w, where.h);
    body::Rect rects[body::kMaxPromptButtons];
    n = labels ? body::promptButtons(where, n, rects) : 0;
    // The text stays above the buttons.
    lv_obj_set_style_pad_bottom(_panel, n > 0 ? body::kPromptButtonsHeight : 20, 0);
    for (int i = 0; i < body::kMaxPromptButtons; ++i) {
        if (i >= n) {
            lv_obj_set_hidden(_buttons[i], true);
            continue;
        }
        lv_obj_set_pos(_buttons[i], rects[i].x, rects[i].y);
        lv_obj_set_size(_buttons[i], rects[i].w, rects[i].h);
        lv_obj_set_style_bg_color(_buttons[i], lv_color_hex(i == pressed ? 0x4A90D9 : 0x2B3A4C), 0);
        lv_label_set_text(_button_labels[i], labels[i]);
        lv_obj_set_hidden(_buttons[i], false);
    }
    if (title && title[0]) {
        lv_label_set_text(_title, title);
        lv_obj_set_hidden(_title, false);
    } else {
        lv_obj_set_hidden(_title, true);
    }
    lv_label_set_text(_text, text ? text : "");
    lv_obj_set_hidden(_image, true);
    lv_obj_set_hidden(_panel, false);
}

void CardView::showImage(const uint8_t* pixels, int32_t w, int32_t h, const body::Rect& where)
{
    clearImage();
    _dsc                 = {};
    _dsc.header.magic    = LV_IMAGE_HEADER_MAGIC;
    _dsc.header.cf       = LV_COLOR_FORMAT_RGB565;
    _dsc.header.w        = static_cast<uint32_t>(w);
    _dsc.header.h        = static_cast<uint32_t>(h);
    _dsc.header.stride   = static_cast<uint32_t>(w) * 2;
    _dsc.data_size       = static_cast<uint32_t>(w) * static_cast<uint32_t>(h) * 2;
    _dsc.data            = pixels;
    lv_image_set_src(_image, &_dsc);
    lv_obj_set_pos(_image, where.x, where.y);
    lv_obj_set_size(_image, w, h);
    lv_obj_set_hidden(_panel, true);
    for (lv_obj_t* b : _buttons) {
        if (b) lv_obj_set_hidden(b, true);
    }
    lv_obj_set_hidden(_image, false);
}

void CardView::setViewfinder(bool on, const char* text)
{
    if (!_image) return;
    lv_obj_set_style_outline_width(_image, on ? 3 : 0, 0);
    const bool show = on && text && text[0];
    if (show) {
        lv_label_set_text(_overlay, text);
        lv_obj_center(_overlay);
    }
    lv_obj_set_hidden(_overlay, !show);
}

void CardView::clearImage()
{
    if (!_image) return;
    lv_obj_set_hidden(_image, true);
    if (_dsc.data) {
        lv_image_set_src(_image, nullptr);  // no image cache here (LV_CACHE_DEF_SIZE 0): nothing to drop
        _dsc = {};
    }
}

void CardView::hide()
{
    lv_obj_set_hidden(_panel, true);
    if (_image) lv_obj_set_hidden(_image, true);
    for (lv_obj_t* b : _buttons) {
        if (b) lv_obj_set_hidden(b, true);
    }
}
