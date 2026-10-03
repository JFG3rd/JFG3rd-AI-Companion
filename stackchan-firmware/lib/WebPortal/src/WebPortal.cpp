#include "WebPortal.h"

#include <WebServer.h>
#include <WiFi.h>

#include "WebPortalAssets.h"
#include "WebPortalPage.h"

namespace {

WebServer server(80);
PortalCallbacks callbacks;
BridgeStatus current_status;
const char* current_device   = "stackchan";
const char* current_firmware = "unknown";
constexpr size_t kMaxBody    = 512;

void sendPage()
{
    server.send_P(200, "text/html; charset=utf-8", kHeadPage);
}

void sendStyle()
{
    server.send_P(200, "text/css; charset=utf-8", kStyleCss);
}

void sendStatus()
{
    JsonDocument doc;
    doc["device"]    = current_device;
    doc["firmware"]  = current_firmware;
    doc["wifi"]      = current_status.wifi_connected;
    doc["ip"]        = current_status.ip;
    doc["websocket"] = current_status.ws_connected;
    doc["rssi"]      = current_status.rssi;
    if (callbacks.status) callbacks.status(doc);
    String out;
    serializeJson(doc, out);
    server.send(200, "application/json", out);
}

// Parse a small JSON POST body, or answer 400 and return false.
bool readBody(JsonDocument& doc)
{
    const String& body = server.arg("plain");
    if (body.length() == 0 || body.length() > kMaxBody) {
        server.send(400, "text/plain", "Expected a small JSON body");
        return false;
    }
    if (deserializeJson(doc, body) != DeserializationError::Ok || !doc.is<JsonObjectConst>()) {
        server.send(400, "text/plain", "Invalid JSON");
        return false;
    }
    return true;
}

void postTrack()
{
    JsonDocument doc;
    if (!readBody(doc)) return;
    const char* err = callbacks.track ? callbacks.track(doc.as<JsonObjectConst>()) : "not available";
    if (err) server.send(400, "text/plain", err);
    else server.send(200, "text/plain", "Saved.");
}

void postHead()
{
    JsonDocument doc;
    if (!readBody(doc)) return;
    const char* action = doc["action"] | "";
    const char* err    = callbacks.head ? callbacks.head(action) : "not available";
    if (err) server.send(400, "text/plain", err);
    else server.send(200, "text/plain", "OK.");
}

}  // namespace

void WebPortal::begin(const char* device_id, const char* firmware, const PortalCallbacks& cb)
{
    _device_id       = device_id;
    _firmware        = firmware;
    current_device   = device_id;
    current_firmware = firmware;
    callbacks        = cb;
}

void WebPortal::startServer()
{
    server.on("/", HTTP_GET, sendPage);
    server.on("/index.html", HTTP_GET, sendPage);
    server.on("/style.css", HTTP_GET, sendStyle);
    server.on("/api/status", HTTP_GET, sendStatus);
    server.on("/api/track", HTTP_POST, postTrack);
    server.on("/api/head", HTTP_POST, postHead);
    server.onNotFound([]() { server.send(404, "text/plain", "Not found"); });
    server.begin();
    _started = true;
}

void WebPortal::tick(const WebSocketBridge& bridge)
{
    current_status = bridge.status();
    if (!_started) {
        if (!current_status.wifi_connected) return;
        startServer();
    }
    server.handleClient();
}
