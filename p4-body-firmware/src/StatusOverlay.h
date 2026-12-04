// StatusOverlay: the bottom status bar (network, IP, Pi link and RTT, fps,
// privacy) and the setup panel shown while the setup access point is up.
// Every call must hold the LVGL lock.
#pragma once

#include <cstdint>

#include "BodyLayout.h"
#include "StatusLeds.h"
#include "lvgl.h"

struct StatusInfo {
    body::LinkState link = body::LinkState::Offline;
    char net_line[96]    = "";  // net_mgr_get_status(): SSID + IP, or the setup AP + password
    char pi_host[64]     = "";
    int32_t rtt_ms       = -1;
    float fps            = 0.0f;
    bool privacy         = false;
    bool show_bar        = true;  // settings.show_status; the setup panel shows regardless
    char listen[48]      = "";    // the Pi's listening, e.g. "tap", "listening..." ("" = not known)
    uint8_t listen_tone  = 0;     // the Talk button: 0 ready (green), 1 listening (red), 2 thinking (amber)
    char cost[16]        = "";    // what Claude has cost or has left, e.g. "$18.40" ("" = not shown)
    uint8_t layout       = 0;     // proto::StatusLayout: what the bar shows
    char clock[8]        = "";    // "14:05" when the time is known
    int32_t rssi         = 0;     // Wi-Fi signal, dBm (0 = not known)
    bool wifi_up         = false;  // the network is up (Wi-Fi or Ethernet)
    bool ethernet        = false;
    bool camera          = false;  // a picture is being taken: the camera symbol, first  // ... on the cable: the Ethernet symbol instead of the Wi-Fi one
    uint8_t cost_level   = 0;     // 0 ok (plain), 1 near (amber), 2 over (red)
};

class StatusOverlay {
public:
    void create(lv_obj_t* screen, const body::BodyLayout& layout);
    void update(const StatusInfo& s);

private:
    lv_obj_t* _bar   = nullptr;
    lv_obj_t* _left  = nullptr;
    lv_obj_t* _right = nullptr;
    lv_obj_t* _cost  = nullptr;
    lv_obj_t* _voice = nullptr;  // the voice input mode, always beside the Talk button
    int _cost_level  = -1;  // last applied colour
    lv_obj_t* _setup = nullptr;
    lv_obj_t* _setup_text = nullptr;
    lv_obj_t* _talk       = nullptr;
    lv_obj_t* _talk_label = nullptr;
    int _talk_tone        = -1;  // last applied (style writes invalidate)
    int _bar_setup = -1;  // bar colour last applied (style writes invalidate)
};
