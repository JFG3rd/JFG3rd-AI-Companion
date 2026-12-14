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

    // The head camera (2026-12-06). These run in the server's task, NOT the main loop (a picture takes
    // ~1 s): they must be thread-safe (HeadCamera is). HTTP-like codes: 200, 403 privacy, 404 no camera,
    // 503 busy, 500 failed.
    std::function<int(const uint8_t** jpeg, size_t* len)> camera_take;  // 200: send it, then camera_done
    std::function<void()> camera_done;
    std::function<int()> live_begin;  // 200: stream, then live_end
    std::function<void()> live_end;
    // 1 a frame copied into dst, 0 none yet, -1 stop. `extra`: more part headers for this frame (each ending
    // in CRLF, e.g. the head's pose stamp "X-Head: yaw,pitch,ms"), "" for none.
    std::function<int(uint8_t* dst, size_t cap, size_t* len, uint32_t* seq, uint32_t timeout_ms, char* extra,
                      size_t extra_cap)>
        live_frame;
    // The screen (the combined screenshot): RGB565 big-endian into dst; 200 with w and h, or 409/503/504.
    std::function<int(uint8_t* dst, size_t cap, int* w, int* h)> screen_grab;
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

    // The key every camera route needs (header X-Camera-Key, from the Pi's camera_key); "" locks the
    // camera (401). Copied; never logged.
    static void setCameraKey(const char* key);
    static bool cameraLocked();

private:
    void startServers();

    const char* _device_id = "stackchan";
    const char* _firmware  = "unknown";
    bool _started          = false;
};
