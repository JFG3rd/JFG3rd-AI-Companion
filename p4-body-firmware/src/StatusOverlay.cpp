#include "StatusOverlay.h"

#include "BodyFonts.h"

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

    _left = makeLabel(_bar, &body_font_16, 0xC8D2DC);
    lv_obj_set_width(_left, (l.status.w - body::kMenuButtonW - body::kTalkButtonW) * 50 / 100);
    lv_label_set_long_mode(_left, LV_LABEL_LONG_DOT);
    lv_obj_align(_left, LV_ALIGN_LEFT_MID, 0, 0);
    _right = makeLabel(_bar, &body_font_16, 0xC8D2DC);
    _cost  = makeLabel(_bar, &body_font_16, 0xC8D2DC);  // left of the right text
    _voice = makeLabel(_bar, &body_font_16, 0xFFFFFF);  // just left of the Talk button
    lv_obj_align(_voice, LV_ALIGN_RIGHT_MID, -(body::kMenuButtonW + body::kButtonGap + body::kTalkButtonW - 4), 0);

    // The Menu button (a tap is hit-tested by the app with body::menuHit()).
    lv_obj_t* menu = lv_obj_create(screen);
    lv_obj_remove_style_all(menu);
    lv_obj_set_pos(menu, l.menu_button.x, l.menu_button.y);
    lv_obj_set_size(menu, l.menu_button.w, l.menu_button.h);
    lv_obj_set_style_bg_opa(menu, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(menu, lv_color_hex(0x2B5C99), 0);
    lv_obj_set_clickable(menu, false);
    lv_obj_set_scrollable(menu, false);
    lv_obj_t* menu_label = makeLabel(menu, &body_font_16, 0xFFFFFF);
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
    lv_obj_t* talk_label = _talk_label = makeLabel(talk, &body_font_16, 0xFFFFFF);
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
    _setup_text = makeLabel(_setup, &body_font_16, 0xFFFFFF);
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

    // What each layout shows (proto::StatusLayout): full, standard, simple, clock, network, minimal.
    const uint8_t lay = s.layout < 6 ? s.layout : 0;
    const bool details = lay == 0 || lay == 4;           // network name, address (and saved networks)
    const bool wifi    = lay != 5;                       // the Wi-Fi symbol
    const bool cost    = lay <= 3;                       // Claude cost
    const bool pi      = lay != 5;
    const bool rtt     = lay == 0 || lay == 1 || lay == 4;
    const bool fps     = lay == 0 || lay == 1;

    char text[128] = "";
    if (s.camera) {
        std::snprintf(text, sizeof(text), BODY_SYMBOL_CAMERA "   ");  // seen whenever it takes a picture
    }
    if (lay == 3 && s.clock[0]) {
        const size_t n0 = std::strlen(text);
        std::snprintf(text + n0, sizeof(text) - n0, "%s   ", s.clock);
    }
    if (wifi) {
        const size_t n = std::strlen(text);
        if (details) {
            char signal[24] = "";
            if (lay == 4 && s.wifi_up && !s.ethernet && s.rssi != 0) {
                std::snprintf(signal, sizeof(signal), "  %ld dBm", static_cast<long>(s.rssi));
            }
            std::snprintf(text + n, sizeof(text) - n, "%s %s%s", s.ethernet ? BODY_SYMBOL_ETHERNET : LV_SYMBOL_WIFI,
                          s.net_line[0] ? s.net_line : "Wi-Fi off", signal);
        } else {
            std::snprintf(text + n, sizeof(text) - n, "%s",
                          s.ethernet ? BODY_SYMBOL_ETHERNET : s.wifi_up ? LV_SYMBOL_WIFI : LV_SYMBOL_WIFI " off");
        }
    }
    setText(_left, text);

    // The voice input mode, always, beside the Talk button.
    char voice[56] = "";
    if (s.privacy) {
        std::snprintf(voice, sizeof(voice), LV_SYMBOL_EYE_CLOSE " Privacy");
    } else if (s.listen[0]) {
        std::snprintf(voice, sizeof(voice), LV_SYMBOL_AUDIO " %s", s.listen);
    }
    setText(_voice, voice);

    char right[96] = "";
    if (pi) {
        size_t n = std::snprintf(right, sizeof(right), "%s", linkText(s.link));
        if (rtt && s.link == body::LinkState::PiConnected && s.rtt_ms >= 0) {
            n += std::snprintf(right + n, sizeof(right) - n, " %ld ms", static_cast<long>(s.rtt_ms));
        }
        if (fps) {
            std::snprintf(right + n, sizeof(right) - n, "   %d fps", static_cast<int>(s.fps + 0.5f));
        }
    }
    setText(_right, right);

    // Right to left: voice mode, Pi status, cost. Then the left text gets the room that is left.
    lv_obj_update_layout(_bar);
    lv_obj_align_to(_right, _voice, LV_ALIGN_OUT_LEFT_MID, voice[0] ? -24 : 0, 0);
    lv_obj_t* leftmost = right[0] ? _right : _voice;
    if (cost && s.cost[0]) {
        char c[40];
        std::snprintf(c, sizeof(c), "Claude %s", s.cost);
        setText(_cost, c);
        if (_cost_level != s.cost_level) {
            _cost_level = s.cost_level;
            static constexpr uint32_t kLevels[] = {0xC8D2DC, 0xF0A030, 0xFF5A4F};
            lv_obj_set_style_text_color(_cost, lv_color_hex(kLevels[s.cost_level < 3 ? s.cost_level : 0]), 0);
        }
        lv_obj_update_layout(_cost);
        lv_obj_align_to(_cost, leftmost, LV_ALIGN_OUT_LEFT_MID, -24, 0);
        lv_obj_set_hidden(_cost, false);
        leftmost = _cost;
    } else {
        lv_obj_set_hidden(_cost, true);
    }
    lv_obj_update_layout(_bar);
    const int32_t room = lv_obj_get_x(leftmost) - lv_obj_get_x(_left) - 24;
    lv_obj_set_width(_left, room > 40 ? room : 40);
}
