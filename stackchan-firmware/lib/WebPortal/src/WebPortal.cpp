#include "WebPortal.h"

#include <WebServer.h>
#include <WiFi.h>

#include <cstdio>

#include "WebPortalAssets.h"

namespace {

WebServer server(80);
BridgeStatus current_status;
const char* current_device = "stackchan";
const char* current_firmware = "unknown";

const char kPage[] = R"HTML(
<!doctype html><html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>StackChan Network</title><link rel="stylesheet" href="/style.css"></head>
<body><main><div class="brand"><div class="brand-mark">SC</div><div><h1>StackChan</h1><div>Device network status</div></div></div>
<p>This portal is the local device dashboard. Wi-Fi credentials remain compile-time configuration for now.</p>
<h2>Live status</h2><div class="status-grid" id="status"><div class="status"><strong>Loading</strong><span>Contacting StackChan...</span></div></div>
<h2>Next step</h2><p>Use the firmware settings in <code>include/secrets.h</code> to change the network, then flash normally over USB or OTA.</p>
<script>function load(){fetch('/api/status').then(r=>r.json()).then(s=>{const rows=[['Device',s.device],['Firmware',s.firmware],['Wi-Fi',s.wifi?'Connected':'Disconnected'],['IP address',s.ip],['Pi link',s.websocket?'Connected':'Waiting'],['RSSI',s.rssi+' dBm']];document.getElementById('status').innerHTML=rows.map(x=>'<div class="status"><strong>'+x[0]+'</strong><span class="'+(x[1]==='Connected'?'online':'')+'">'+x[1]+'</span></div>').join('')}).catch(()=>{document.getElementById('status').innerHTML='<div class="status"><strong>Unavailable</strong><span>Could not read device status.</span></div>'})}load();setInterval(load,3000);</script>
</main></body></html>
)HTML";

void sendPage()
{
    server.send(200, "text/html; charset=utf-8", kPage);
}

void sendStyle()
{
    server.send_P(200, "text/css; charset=utf-8", kStyleCss);
}

void sendStatus()
{
    char body[384];
    const bool wifi = current_status.wifi_connected;
    std::snprintf(body, sizeof(body),
                  "{\"device\":\"%s\",\"firmware\":\"%s\",\"wifi\":%s,\"ip\":\"%s\",\"websocket\":%s,\"rssi\":%ld}",
                  current_device, current_firmware, wifi ? "true" : "false", current_status.ip,
                  current_status.ws_connected ? "true" : "false",
                  static_cast<long>(current_status.rssi));
    server.send(200, "application/json", body);
}

}  // namespace

void WebPortal::begin(const char* device_id, const char* firmware)
{
    _device_id = device_id;
    _firmware = firmware;
    current_device = device_id;
    current_firmware = firmware;
}

void WebPortal::startServer()
{
    server.on("/", HTTP_GET, sendPage);
    server.on("/wifi-setup.html", HTTP_GET, sendPage);
    server.on("/style.css", HTTP_GET, sendStyle);
    server.on("/api/status", HTTP_GET, sendStatus);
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