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

    hide();
}

void CardView::show(const char* title, const char* text, const body::Rect& where)
{
    lv_obj_set_pos(_panel, where.x, where.y);
    lv_obj_set_size(_panel, where.w, where.h);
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
}
