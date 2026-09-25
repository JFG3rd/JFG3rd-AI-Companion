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
};

class StatusOverlay {
public:
    void create(lv_obj_t* screen, const body::BodyLayout& layout);
    void update(const StatusInfo& s);

private:
    lv_obj_t* _bar   = nullptr;
    lv_obj_t* _left  = nullptr;
    lv_obj_t* _right = nullptr;
    lv_obj_t* _setup = nullptr;
    lv_obj_t* _setup_text = nullptr;
    int _bar_setup = -1;  // bar colour last applied (style writes invalidate)
};
