#include "StatusOverlay.h"

#include <cstdio>
#include <cstring>

namespace {

lv_obj_t* makeLabel(lv_obj_t* parent, const lv_font_t* font, uint32_t color)
{
    lv_obj_t* l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, "");
    return l;
}

// Only touch a label when its text changes: set_text always invalidates.
void setText(lv_obj_t* label, const char* text)
{
    if (std::strcmp(lv_label_get_text(label), text) != 0) {
        lv_label_set_text(label, text);
    }
}

const char* linkText(body::LinkState s)
{
    switch (s) {
        case body::LinkState::PiConnected: return "Pi " LV_SYMBOL_OK;
        case body::LinkState::WifiUp:      return "Pi " LV_SYMBOL_REFRESH;
        case body::LinkState::Joining:     return "Wi-Fi " LV_SYMBOL_REFRESH;
        case body::LinkState::SetupAp:     return "Setup";
        case body::LinkState::Offline:
        default:                           return "Offline";
    }
}

}  // namespace

void StatusOverlay::create(lv_obj_t* screen, const body::BodyLayout& l)
{
    _bar = lv_obj_create(screen);
    lv_obj_remove_style_all(_bar);
    lv_obj_set_pos(_bar, l.status.x, l.status.y);
    lv_obj_set_size(_bar, l.status.w, l.status.h);
    lv_obj_set_style_bg_opa(_bar, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(_bar, lv_color_hex(0x181E26), 0);
    lv_obj_set_style_pad_hor(_bar, 12, 0);
    lv_obj_set_clickable(_bar, false);
    lv_obj_set_scrollable(_bar, false);

    _left = makeLabel(_bar, &lv_font_montserrat_16, 0xC8D2DC);
    lv_obj_set_width(_left, (l.status.w - body::kMenuButtonW - body::kTalkButtonW) * 50 / 100);
    lv_label_set_long_mode(_left, LV_LABEL_LONG_DOT);
    lv_obj_align(_left, LV_ALIGN_LEFT_MID, 0, 0);
    _right = makeLabel(_bar, &lv_font_montserrat_16, 0xC8D2DC);
    lv_obj_align(_right, LV_ALIGN_RIGHT_MID, -(body::kMenuButtonW + body::kButtonGap + body::kTalkButtonW - 4), 0);

    // The Menu button (a tap is hit-tested by the app with body::menuHit()).
    lv_obj_t* menu = lv_obj_create(screen);
    lv_obj_remove_style_all(menu);
    lv_obj_set_pos(menu, l.menu_button.x, l.menu_button.y);
    lv_obj_set_size(menu, l.menu_button.w, l.menu_button.h);
    lv_obj_set_style_bg_opa(menu, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(menu, lv_color_hex(0x2B5C99), 0);
    lv_obj_set_clickable(menu, false);
    lv_obj_set_scrollable(menu, false);
    lv_obj_t* menu_label = makeLabel(menu, &lv_font_montserrat_16, 0xFFFFFF);
    lv_label_set_text(menu_label, LV_SYMBOL_LIST "  Menu");
    lv_obj_center(menu_label);

    // The Talk button: the same as the Talk keycap (hit-tested with body::talkHit()).
    lv_obj_t* talk = _talk = lv_obj_create(screen);
    lv_obj_remove_style_all(talk);
    lv_obj_set_pos(talk, l.talk_button.x, l.talk_button.y);
    lv_obj_set_size(talk, l.talk_button.w, l.talk_button.h);
    lv_obj_set_style_bg_opa(talk, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(talk, lv_color_hex(0x2E7D4F), 0);
    lv_obj_set_clickable(talk, false);
    lv_obj_set_scrollable(talk, false);
    lv_obj_t* talk_label = _talk_label = makeLabel(talk, &lv_font_montserrat_16, 0xFFFFFF);
    lv_label_set_text(talk_label, LV_SYMBOL_AUDIO "  Talk");
    lv_obj_center(talk_label);

    // Setup panel: where the card goes, since no card can arrive without the Pi.
    _setup = lv_obj_create(screen);
    lv_obj_remove_style_all(_setup);
    lv_obj_set_pos(_setup, l.card.x, l.card.y);
    lv_obj_set_size(_setup, l.card.w, l.card.h);
    lv_obj_set_style_bg_opa(_setup, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(_setup, lv_color_hex(0x10264A), 0);
    lv_obj_set_style_radius(_setup, 16, 0);
    lv_obj_set_style_border_width(_setup, 2, 0);
    lv_obj_set_style_border_color(_setup, lv_color_hex(0x3C78FF), 0);
    lv_obj_set_style_pad_all(_setup, 20, 0);
    lv_obj_set_clickable(_setup, false);
    lv_obj_set_scrollable(_setup, false);
    _setup_text = makeLabel(_setup, &lv_font_montserrat_16, 0xFFFFFF);
    lv_obj_set_width(_setup_text, LV_PCT(100));
    lv_label_set_long_mode(_setup_text, LV_LABEL_LONG_WRAP);
    lv_obj_set_hidden(_setup, true);
}

void StatusOverlay::update(const StatusInfo& s)
{
    // The Talk button follows the listening: green ready, red listening, amber thinking.
    if (_talk && _talk_tone != s.listen_tone) {
        _talk_tone = s.listen_tone;
        static constexpr uint32_t kTones[] = {0x2E7D4F, 0xC0392B, 0xB7791F};
        static constexpr const char* kLabels[] = {LV_SYMBOL_AUDIO "  Talk", LV_SYMBOL_AUDIO "  Listening", "Thinking..."};
        const int t = s.listen_tone < 3 ? s.listen_tone : 0;
        lv_obj_set_style_bg_color(_talk, lv_color_hex(kTones[t]), 0);
        setText(_talk_label, kLabels[t]);
    }
    const bool setup = s.link == body::LinkState::SetupAp;
    if (setup) {
        char text[320];
        std::snprintf(text, sizeof(text),
                      LV_SYMBOL_WIFI " Wi-Fi setup\n\n"
                      "Join the network shown below from a phone or laptop, then open "
                      "http://192.168.4.1/ and choose your Wi-Fi.\n\n%s\n\n"
                      "The password uses only 0-9 and A-F: every round character is the digit zero.",
                      s.net_line);
        setText(_setup_text, text);
        lv_obj_set_hidden(_setup, false);
    } else {
        lv_obj_set_hidden(_setup, true);
    }

    if (!s.show_bar && !setup) {
        lv_obj_set_hidden(_bar, true);
        return;
    }
    lv_obj_set_hidden(_bar, false);
    if (_bar_setup != static_cast<int>(setup)) {
        _bar_setup = static_cast<int>(setup);
        lv_obj_set_style_bg_color(_bar, lv_color_hex(setup ? 0x10264A : 0x181E26), 0);
    }

    char text[128];
    std::snprintf(text, sizeof(text), LV_SYMBOL_WIFI " %s", s.net_line[0] ? s.net_line : "Wi-Fi off");
    setText(_left, text);

    char rtt[16] = "";
    if (s.link == body::LinkState::PiConnected && s.rtt_ms >= 0) {
        std::snprintf(rtt, sizeof(rtt), " %ld ms", static_cast<long>(s.rtt_ms));
    }
    char listen[56] = "";
    if (s.listen[0] && !s.privacy) {
        std::snprintf(listen, sizeof(listen), LV_SYMBOL_AUDIO " %s   ", s.listen);
    }
    std::snprintf(text, sizeof(text), "%s%s%s%s   %d fps", listen,
                  s.privacy ? LV_SYMBOL_EYE_CLOSE " Privacy   " : "", linkText(s.link), rtt,
                  static_cast<int>(s.fps + 0.5f));
    setText(_right, text);
}
