// WebPortal: the head's device console (https://<head>/ and its mDNS name).
//
// The page (WebPortalPage.h) works without the Pi: status, following people,
// a live radar plot, head actions, and links to the body's console and the
// Pi's control panel. The App fills in the data and applies the actions
// through callbacks; they run from tick(), i.e. in the App's main loop, so
// they may touch App state directly.
//
// M1.4 (2026-12-05): ESP-IDF's HTTPS server (443) with the head's certificate from the robot CA
// (self-signed until paired); port 80 only redirects. Every page and API needs the login, the one of
// all three robot pages (shared/firmware/WebAuth: /login, /sso/...). The server's own task takes each
// request and hands it to tick() (a queue), which runs the callbacks and answers; static files are
// sent from the server's task directly.
#pragma once

#include <ArduinoJson.h>

#include <cstddef>
#include <cstdint>
#include <functional>

#include "WebSocketBridge.h"
#include "WifiStore.h"

struct PortalCallbacks {
    // Fill /api/status (the page polls it about once a second).
    std::function<void(JsonDocument&)> status;
    // POST /api/track {enabled?, face_rise_mm?}: nullptr = ok, else the error text.
    std::function<const char*(JsonObjectConst)> track;
    // POST /api/head {action: "auto"|"ahead"|"selftest"}: nullptr = ok, else the error text.
    std::function<const char*(const char* action)> head;
    // POST /api/pair/forget: forget the Pi (its CA, the head's certificate) and pair again.
    std::function<void()> forget_pi;
};

class WebPortal {
public:
    // networks and bridge: the Wi-Fi page (shared/web/wifi-setup.html, the same
    // routes as the body display's console). Both must outlive the portal.
    void begin(const char* device_id, const char* firmware, const PortalCallbacks& callbacks, WifiStore& networks,
               WebSocketBridge& bridge, const char* ota_password);
    void tick(const WebSocketBridge& bridge);

    // The HTTPS certificate and key (DER; copied). Before the server starts, or later: HTTPS then
    // restarts with them (call from the main loop).
    void setTls(const uint8_t* cert, size_t cert_len, const uint8_t* key, size_t key_len);

private:
    void startServers();

    const char* _device_id = "stackchan";
    const char* _firmware  = "unknown";
    bool _started          = false;
};
