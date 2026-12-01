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
WifiStore* networks          = nullptr;
WebSocketBridge* bridge      = nullptr;
uint32_t restart_at          = 0;  // millis(); 0 = none (a Wi-Fi change restarts to apply)

void restartSoon()
{
    restart_at = millis() + 1200;  // let the reply reach the browser first
    if (restart_at == 0) restart_at = 1;
}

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

// ---- the Wi-Fi page: the same routes and JSON as the body display's console ----

void sendWifiPage()
{
    server.send_P(200, "text/html; charset=utf-8", kWifiSetupHtml);
}

void sendAppJs()
{
    server.send_P(200, "application/javascript; charset=utf-8", kAppJs);
}

void addIp(JsonObject o, const char* key, uint32_t ip)
{
    char text[16];
    wifi::formatIp(ip, text, sizeof(text));
    o[key] = text;
}

void sendNetwork()
{
    JsonDocument doc;
    doc["device"]    = "head";
    doc["max"]       = wifi::kMaxNetworks;
    doc["ap_mode"]   = false;  // the head has no setup access point
    doc["connected"] = current_status.wifi_connected;
    doc["mode"]      = "auto";
    doc["ssid"]      = current_status.wifi_connected ? current_status.ssid : "";
    doc["hostname"]  = current_device;
    doc["ip"]        = current_status.wifi_connected ? current_status.ip : "";
    doc["netmask"]   = current_status.wifi_connected ? WiFi.subnetMask().toString() : "";
    doc["gateway"]   = current_status.wifi_connected ? WiFi.gatewayIP().toString() : "";
    JsonArray saved  = doc["saved"].to<JsonArray>();
    const wifi::WifiList list = networks ? networks->snapshot() : wifi::WifiList{};
    for (size_t i = 0; i < list.count(); ++i) {
        const wifi::Network& n = list.at(i);  // never the password: no login on this page
        JsonObject e = saved.add<JsonObject>();
        e["ssid"]    = n.ssid;
        e["static"]  = n.ip.use_static;
        addIp(e, "ip", n.ip.ip);
        addIp(e, "netmask", n.ip.netmask);
        addIp(e, "gateway", n.ip.gateway);
        addIp(e, "dns", n.ip.dns);
    }
    String out;
    serializeJson(doc, out);
    server.send(200, "application/json", out);
}

void getScanWifi()
{
    if (bridge) bridge->requestScan();
    server.send(200, "text/plain", "OK");
}

void getScanResults()
{
    static ScanResult found[kScanMax];
    bool scanning = false;
    const size_t n = bridge ? bridge->scanResults(found, kScanMax, scanning) : 0;
    if (n == 0 && !scanning && bridge) {
        bridge->requestScan();  // nothing yet: the first poll after loading starts one
        scanning = true;
    }
    JsonDocument doc;
    JsonArray ssids = doc["ssids"].to<JsonArray>();
    JsonArray nets  = doc["networks"].to<JsonArray>();
    for (size_t i = 0; i < n; ++i) {
        ssids.add(found[i].ssid);
        JsonObject e = nets.add<JsonObject>();
        e["ssid"]    = found[i].ssid;
        e["rssi"]    = found[i].rssi;
    }
    doc["inProgress"] = scanning;
    String out;
    serializeJson(doc, out);
    server.send(200, "application/json", out);
}

void postSaveWifi()
{
    JsonDocument doc;
    if (!readBody(doc)) return;
    const char* ssid = doc["ssid"] | "";
    const char* pass = doc["password"] | "";
    if (!networks || !networks->add(ssid, pass)) {
        server.send(400, "text/plain", "Network name 1..32 and password up to 63 characters, please.");
        return;
    }
    server.send(200, "text/plain", String("Saved ") + ssid + " as the preferred network.");
    restartSoon();
}

void postOrder()
{
    JsonDocument doc;
    if (!readBody(doc)) return;
    const char* ssid = doc["ssid"] | "";
    const int index  = doc["index"] | -1;
    if (index < 0) {
        server.send(400, "text/plain", "Expected {\"ssid\", \"index\"}");
        return;
    }
    if (!networks || !networks->move(ssid, static_cast<size_t>(index))) {
        server.send(404, "text/plain", "Not a saved network");
        return;
    }
    server.send(200, "text/plain", "Order saved. It applies the next time the head joins a network.");
}

void postForget()
{
    JsonDocument doc;
    if (!readBody(doc)) return;
    if (!networks || !networks->forget(doc["ssid"] | "")) {
        server.send(404, "text/plain", "Not a saved network");
        return;
    }
    server.send(200, "text/plain", "Network forgotten.");
}

void postIp()
{
    JsonDocument doc;
    if (!readBody(doc)) return;
    const char* ssid = doc["ssid"] | "";
    wifi::IpConfig ip;
    ip.use_static = doc["static"] | false;
    if (ip.use_static) {
        const char* dns = doc["dns"] | "";
        if (!wifi::parseIp(doc["ip"] | "", ip.ip) || !wifi::parseIp(doc["netmask"] | "", ip.netmask) ||
            !wifi::parseIp(doc["gateway"] | "", ip.gateway) || (dns[0] && !wifi::parseIp(dns, ip.dns))) {
            server.send(400, "text/plain", "Address, mask and gateway must be a.b.c.d (DNS may be empty).");
            return;
        }
    }
    if (!networks || !networks->setIp(ssid, ip)) {
        server.send(404, "text/plain", "Not a saved network");
        return;
    }
    server.send(200, "text/plain",
                ip.use_static ? "Fixed address saved. The head restarts now; reach it at the new address."
                              : "DHCP saved. The head restarts now.");
    restartSoon();
}

void postReboot()
{
    server.send(200, "text/plain", "Restarting.");
    restartSoon();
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

void WebPortal::begin(const char* device_id, const char* firmware, const PortalCallbacks& cb, WifiStore& nets,
                      WebSocketBridge& br)
{
    networks         = &nets;
    bridge           = &br;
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
    server.on("/wifi-setup.html", HTTP_GET, sendWifiPage);
    server.on("/app.js", HTTP_GET, sendAppJs);
    server.on("/api/network", HTTP_GET, sendNetwork);
    server.on("/scanWifi", HTTP_GET, getScanWifi);
    server.on("/wifiScanResults", HTTP_GET, getScanResults);
    server.on("/saveWiFi", HTTP_POST, postSaveWifi);
    server.on("/api/network/order", HTTP_POST, postOrder);
    server.on("/api/network/forget", HTTP_POST, postForget);
    server.on("/api/network/ip", HTTP_POST, postIp);
    server.on("/reboot", HTTP_POST, postReboot);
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
    if (restart_at != 0 && static_cast<int32_t>(millis() - restart_at) >= 0) {
        ESP.restart();  // a Wi-Fi change: rejoin with it
    }
}
