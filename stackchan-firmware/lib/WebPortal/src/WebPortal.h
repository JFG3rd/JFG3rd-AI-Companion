// WebPortal: the head's device console (http://<head>/ and its mDNS name).
//
// The page (WebPortalPage.h) works without the Pi: status, following people,
// a live radar plot, head actions, and links to the body's console and the
// Pi's control panel. The App fills in the data and applies the actions
// through callbacks; they run from tick(), i.e. in the App's main loop, so
// they may touch App state directly.
#pragma once

#include <ArduinoJson.h>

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
};

class WebPortal {
public:
    // networks and bridge: the Wi-Fi page (shared/web/wifi-setup.html, the same
    // routes as the body display's console). Both must outlive the portal.
    void begin(const char* device_id, const char* firmware, const PortalCallbacks& callbacks, WifiStore& networks,
               WebSocketBridge& bridge);
    void tick(const WebSocketBridge& bridge);

private:
    void startServer();

    const char* _device_id = "stackchan";
    const char* _firmware  = "unknown";
    bool _started          = false;
};
