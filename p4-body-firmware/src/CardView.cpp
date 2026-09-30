#include "CardView.h"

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
    lv_obj_set_style_text_font(_title, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(_title, lv_color_hex(0xFFFFFF), 0);

    _text = lv_label_create(_panel);
    lv_obj_set_width(_text, LV_PCT(100));
    lv_label_set_long_mode(_text, LV_LABEL_LONG_WRAP);
    // 24 px: readable across a room. body::cardFits() assumes this font.
    lv_obj_set_style_text_font(_text, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(_text, lv_color_hex(0xDFE6EE), 0);
    lv_obj_set_style_text_line_space(_text, 4, 0);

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
        lv_obj_set_style_text_font(label, &lv_font_montserrat_24, 0);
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
    lv_obj_set_hidden(_panel, false);
}

void CardView::hide()
{
    lv_obj_set_hidden(_panel, true);
    for (lv_obj_t* b : _buttons) {
        if (b) lv_obj_set_hidden(b, true);
    }
}
