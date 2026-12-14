#include "WebPortal.h"

#include "LogRing.h"

#include <WiFi.h>

#include <cstring>

#include "esp_http_server.h"
#include "esp_https_server.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "webauth_httpd.h"

#include "WebPortalAssets.h"
#include "WebPortalPage.h"

namespace {

const char* TAG = "portal";

httpd_handle_t s_https = nullptr;  // the pages (443)
httpd_handle_t s_http  = nullptr;  // port 80: redirects to HTTPS (everything, if HTTPS is down)
uint8_t* s_cert        = nullptr;
uint8_t* s_key         = nullptr;
size_t s_cert_len = 0, s_key_len = 0;

PortalCallbacks callbacks;
BridgeStatus current_status;
const char* current_device   = "stackchan";
const char* current_firmware = "unknown";
constexpr size_t kMaxBody    = 512;
WifiStore* networks          = nullptr;
WebSocketBridge* bridge      = nullptr;
uint32_t restart_at          = 0;  // millis(); 0 = none (a Wi-Fi change restarts to apply)

// A request handed from the server's task to the main loop, and its answer.
struct Job {
    void (*fn)(Job&) = nullptr;
    String body;
    int status       = 200;
    const char* type = "text/plain";
    String text;
    bool done      = false;  // guarded by s_jobs_lock
    bool abandoned = false;  // the server's task gave up waiting: the main loop frees it
    SemaphoreHandle_t ready = nullptr;

    void reply(int code, const char* content_type, const String& out)
    {
        status = code;
        type   = content_type;
        text   = out;
    }
};
QueueHandle_t s_jobs = nullptr;
portMUX_TYPE s_jobs_lock = portMUX_INITIALIZER_UNLOCKED;

void freeJob(Job* job)
{
    vSemaphoreDelete(job->ready);
    delete job;
}

void restartSoon()
{
    restart_at = millis() + 1200;  // let the reply reach the browser first
    if (restart_at == 0) restart_at = 1;
}

void sendStatus(Job& job)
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
    job.reply(200, "application/json", out);
}

// Parse a small JSON POST body, or answer 400 and return false.
bool readBody(Job& job, JsonDocument& doc)
{
    const String& body = job.body;
    if (body.length() == 0 || body.length() > kMaxBody) {
        job.reply(400, "text/plain", "Expected a small JSON body");
        return false;
    }
    if (deserializeJson(doc, body) != DeserializationError::Ok || !doc.is<JsonObjectConst>()) {
        job.reply(400, "text/plain", "Invalid JSON");
        return false;
    }
    return true;
}

void postTrack(Job& job)
{
    JsonDocument doc;
    if (!readBody(job, doc)) return;
    const char* err = callbacks.track ? callbacks.track(doc.as<JsonObjectConst>()) : "not available";
    if (err) job.reply(400, "text/plain", err);
    else job.reply(200, "text/plain", "Saved.");
}

// ---- the Wi-Fi page: the same routes and JSON as the body display's console ----



void addIp(JsonObject o, const char* key, uint32_t ip)
{
    char text[16];
    wifi::formatIp(ip, text, sizeof(text));
    o[key] = text;
}

void sendNetwork(Job& job)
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
    job.reply(200, "application/json", out);
}

void getScanWifi(Job& job)
{
    if (bridge) bridge->requestScan();
    job.reply(200, "text/plain", "OK");
}

void getScanResults(Job& job)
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
    job.reply(200, "application/json", out);
}

void postSaveWifi(Job& job)
{
    JsonDocument doc;
    if (!readBody(job, doc)) return;
    const char* ssid = doc["ssid"] | "";
    const char* pass = doc["password"] | "";
    if (!networks || !networks->add(ssid, pass)) {
        job.reply(400, "text/plain", "Network name 1..32 and password up to 63 characters, please.");
        return;
    }
    job.reply(200, "text/plain", String("Saved ") + ssid + " as the preferred network.");
    restartSoon();
}

void postOrder(Job& job)
{
    JsonDocument doc;
    if (!readBody(job, doc)) return;
    const char* ssid = doc["ssid"] | "";
    const int index  = doc["index"] | -1;
    if (index < 0) {
        job.reply(400, "text/plain", "Expected {\"ssid\", \"index\"}");
        return;
    }
    if (!networks || !networks->move(ssid, static_cast<size_t>(index))) {
        job.reply(404, "text/plain", "Not a saved network");
        return;
    }
    job.reply(200, "text/plain", "Order saved. It applies the next time the head joins a network.");
}

void postForget(Job& job)
{
    JsonDocument doc;
    if (!readBody(job, doc)) return;
    if (!networks || !networks->forget(doc["ssid"] | "")) {
        job.reply(404, "text/plain", "Not a saved network");
        return;
    }
    job.reply(200, "text/plain", "Network forgotten.");
}

void postIp(Job& job)
{
    JsonDocument doc;
    if (!readBody(job, doc)) return;
    const char* ssid = doc["ssid"] | "";
    wifi::IpConfig ip;
    ip.use_static = doc["static"] | false;
    if (ip.use_static) {
        const char* dns = doc["dns"] | "";
        if (!wifi::parseIp(doc["ip"] | "", ip.ip) || !wifi::parseIp(doc["netmask"] | "", ip.netmask) ||
            !wifi::parseIp(doc["gateway"] | "", ip.gateway) || (dns[0] && !wifi::parseIp(dns, ip.dns))) {
            job.reply(400, "text/plain", "Address, mask and gateway must be a.b.c.d (DNS may be empty).");
            return;
        }
    }
    if (!networks || !networks->setIp(ssid, ip)) {
        job.reply(404, "text/plain", "Not a saved network");
        return;
    }
    job.reply(200, "text/plain",
                ip.use_static ? "Fixed address saved. The head restarts now; reach it at the new address."
                              : "DHCP saved. The head restarts now.");
    restartSoon();
}

// POST /api/network/ap {"bssid": "AA:BB:CC:DD:EE:FF" | ""} (2026-12-07): pin the head to one access point of
// its network, or "" for the strongest. Saved; the head moves at once (its Pi link drops for a few seconds).
void postAp(Job& job)
{
    JsonDocument doc;
    if (!readBody(job, doc)) return;
    const char* bssid = doc["bssid"] | "";
    if (!bridge || !bridge->setPinnedAp(bssid)) {
        job.reply(400, "text/plain", "The access point must look like AA:BB:CC:DD:EE:FF (or be empty).");
        return;
    }
    job.reply(200, "text/plain", bssid[0] ? "Pinned. The head moves to it now if it is elsewhere." : "Not pinned: the strongest.");
}

void postReboot(Job& job)
{
    job.reply(200, "text/plain", "Restarting.");
    restartSoon();
}

void postHead(Job& job)
{
    JsonDocument doc;
    if (!readBody(job, doc)) return;
    const char* action = doc["action"] | "";
    const char* err    = callbacks.head ? callbacks.head(action) : "not available";
    if (err) job.reply(400, "text/plain", err);
    else job.reply(200, "text/plain", "OK.");
}


void postForgetPi(Job& job)
{
    if (!callbacks.forget_pi) {
        job.reply(404, "text/plain", "not available");
        return;
    }
    callbacks.forget_pi();
    job.reply(200, "text/plain", "Forgot the Pi: the head asks to pair again (accept it on Companion Control).");
}

const char* statusLine(int code)
{
    switch (code) {
        case 200: return "200 OK";
        case 400: return "400 Bad Request";
        case 404: return "404 Not Found";
        default: return "500 Internal Server Error";
    }
}

// The server's task: hand the request to the main loop and wait for its answer.
esp_err_t queued(httpd_req_t* req, void (*fn)(Job&))
{
    Job* job   = new Job;
    job->fn    = fn;
    job->ready = xSemaphoreCreateBinary();
    if (req->content_len > 0) {
        if (req->content_len > kMaxBody) {
            freeJob(job);
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Expected a small JSON body");
        }
        char* buf = static_cast<char*>(malloc(kMaxBody + 1));  // not on the server task's small stack
        if (!buf) {
            freeJob(job);
            return httpd_resp_send_500(req);
        }
        size_t got = 0;
        while (got < req->content_len) {
            const int n = httpd_req_recv(req, buf + got, req->content_len - got);
            if (n <= 0) {
                free(buf);
                freeJob(job);
                return ESP_FAIL;
            }
            got += static_cast<size_t>(n);
        }
        buf[got]  = '\0';
        job->body = buf;
        free(buf);
    }
    if (!job->ready || xQueueSend(s_jobs, &job, 0) != pdTRUE) {
        if (job->ready) freeJob(job);
        else delete job;
        httpd_resp_set_status(req, "503 Service Unavailable");
        return httpd_resp_sendstr(req, "busy");
    }
    const bool answered = xSemaphoreTake(job->ready, pdMS_TO_TICKS(5000)) == pdTRUE;
    bool done = answered;
    if (!answered) {
        taskENTER_CRITICAL(&s_jobs_lock);
        done = job->done;
        if (!done) job->abandoned = true;  // the main loop frees it when it gets to it
        taskEXIT_CRITICAL(&s_jobs_lock);
        if (done) xSemaphoreTake(job->ready, portMAX_DELAY);  // answered just now: its give is on the way
    }
    if (!done) {
        httpd_resp_set_status(req, "503 Service Unavailable");
        return httpd_resp_sendstr(req, "the head is busy");
    }
    httpd_resp_set_status(req, statusLine(job->status));
    httpd_resp_set_type(req, job->type);
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    const esp_err_t r = httpd_resp_send(req, job->text.c_str(), static_cast<ssize_t>(job->text.length()));
    freeJob(job);
    return r;
}

esp_err_t sendStatic(httpd_req_t* req, const char* type, const char* data)
{
    httpd_resp_set_type(req, type);
    httpd_resp_set_hdr(req, "Cache-Control", "no-store, must-revalidate");
    return httpd_resp_send(req, data, static_cast<ssize_t>(std::strlen(data)));
}

esp_err_t hPage(httpd_req_t* r) { return sendStatic(r, "text/html; charset=utf-8", kHeadPage); }
esp_err_t hStyle(httpd_req_t* r) { return sendStatic(r, "text/css; charset=utf-8", kStyleCss); }
esp_err_t hWifiPage(httpd_req_t* r) { return sendStatic(r, "text/html; charset=utf-8", kWifiSetupHtml); }
esp_err_t hAppJs(httpd_req_t* r) { return sendStatic(r, "application/javascript; charset=utf-8", kAppJs); }
// ------------------------------------------------------------------ the head camera (2026-12-06)
// In the server's task (a picture takes about a second; the main loop must not wait for it). Every
// camera route needs the Pi's camera key (X-Camera-Key), not the login: only the Pi takes pictures.

char s_camera_key[33]       = "";
portMUX_TYPE s_camkey_lock  = portMUX_INITIALIZER_UNLOCKED;
constexpr size_t kLiveFrameMax  = 48 * 1024;
constexpr int64_t kLiveMaxUs    = 5LL * 60 * 1000 * 1000;  // a live view ends after 5 minutes

bool cameraKeyOk(httpd_req_t* req)
{
    char given[40] = "";
    if (httpd_req_get_hdr_value_str(req, "X-Camera-Key", given, sizeof(given)) != ESP_OK) return false;
    char key[33];
    taskENTER_CRITICAL(&s_camkey_lock);
    std::memcpy(key, s_camera_key, sizeof(key));
    taskEXIT_CRITICAL(&s_camkey_lock);
    if (!key[0]) return false;  // no key yet: locked (fails closed)
    const size_t a = std::strlen(given), b = std::strlen(key);
    unsigned diff  = static_cast<unsigned>(a ^ b);
    for (size_t i = 0; i < a && i < b; ++i) diff |= static_cast<unsigned>(given[i] ^ key[i]);
    std::memset(key, 0, sizeof(key));
    return diff == 0;
}

esp_err_t plainReply(httpd_req_t* req, const char* status, const char* text)
{
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "text/plain");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, text);
}

esp_err_t cameraRefused(httpd_req_t* req, int code)
{
    switch (code) {
        case 403: return plainReply(req, "403 Forbidden", "privacy is on");
        case 404: return plainReply(req, "404 Not Found", "no camera");
        case 503: return plainReply(req, "503 Service Unavailable", "the camera is busy");
        default: return plainReply(req, "500 Internal Server Error", "the picture failed");
    }
}

esp_err_t hCameraJpg(httpd_req_t* req)
{
    if (!cameraKeyOk(req)) {
        ESP_LOGW(TAG, "camera: %s refused (no or wrong X-Camera-Key)", req->uri);
        return plainReply(req, "401 Unauthorized", "the camera needs its key");
    }
    if (!callbacks.camera_take) return cameraRefused(req, 404);
    const uint8_t* jpeg = nullptr;
    size_t len          = 0;
    const int code      = callbacks.camera_take(&jpeg, &len);
    if (code != 200 || !jpeg) return cameraRefused(req, code);
    httpd_resp_set_type(req, "image/jpeg");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    const esp_err_t r = httpd_resp_send(req, reinterpret_cast<const char*>(jpeg), static_cast<ssize_t>(len));
    if (callbacks.camera_done) callbacks.camera_done();
    return r;
}

// GET /api/screen.raw (2026-12-13): the screen for the Pi's combined screenshot, behind the camera key.
// "JFGS", width, height (u16 LE), format 0 (RGB565 big-endian), rotation 0, 2 reserved; then the pixels.
esp_err_t hScreen(httpd_req_t* req)
{
    if (!cameraKeyOk(req)) {
        ESP_LOGW(TAG, "screen: refused (no or wrong X-Camera-Key)");
        return plainReply(req, "401 Unauthorized", "the screen needs the camera key");
    }
    if (!callbacks.screen_grab) return plainReply(req, "404 Not Found", "no screenshots");
    constexpr size_t kHeader = 12, kCap = 320 * 240 * 2;
    auto* buf = static_cast<uint8_t*>(heap_caps_malloc(kHeader + kCap, MALLOC_CAP_SPIRAM));
    if (!buf) return plainReply(req, "503 Service Unavailable", "no memory for the screen");
    int w = 0, h = 0;
    const int code = callbacks.screen_grab(buf + kHeader, kCap, &w, &h);
    esp_err_t r;
    if (code == 200) {
        const uint8_t head[kHeader] = {'J', 'F', 'G', 'S', static_cast<uint8_t>(w), static_cast<uint8_t>(w >> 8),
                                       static_cast<uint8_t>(h), static_cast<uint8_t>(h >> 8), 0, 0, 0, 0};
        std::memcpy(buf, head, kHeader);
        httpd_resp_set_type(req, "application/octet-stream");
        httpd_resp_set_hdr(req, "Cache-Control", "no-store");
        r = httpd_resp_send(req, reinterpret_cast<const char*>(buf), static_cast<ssize_t>(kHeader + w * h * 2));
        ESP_LOGI(TAG, "screen: %dx%d sent", w, h);
    } else if (code == 409) {
        r = plainReply(req, "409 Conflict", "the status screen is up");
    } else {
        r = plainReply(req, "503 Service Unavailable", "no screen picture yet");
    }
    heap_caps_free(buf);
    return r;
}

// The live view's senders (2026-12-10): kLiveWorkers tasks started once, each waiting for a request.
// Before, each live view started a task that deleted itself at the end (vTaskDeleteWithCaps on its PSRAM
// stack); that path panicked in the scheduler (12-07, 12-10 09:03) and hung the head (12-10 00:41), each time
// just after eye contact stopped. Core 1 at the main loop's priority (2026-12-09): encrypting ~5 frames a
// second (AES-GCM, partly in software) on core 0 starved its idle task.
constexpr int kLiveWorkers = 2;  // = HeadCamera::kMaxViewers
QueueHandle_t s_live = nullptr;

void streamLive(httpd_req_t* req)
{
    auto* buf    = static_cast<uint8_t*>(heap_caps_malloc(kLiveFrameMax, MALLOC_CAP_SPIRAM));
    const int64_t until = esp_timer_get_time() + kLiveMaxUs;
    uint32_t seq = 0;
    if (buf) {
        httpd_resp_set_type(req, "multipart/x-mixed-replace; boundary=frame");
        httpd_resp_set_hdr(req, "Cache-Control", "no-store");
        while (esp_timer_get_time() < until) {
            size_t len  = 0;
            char extra[64] = "";
            const int r    = callbacks.live_frame(buf, kLiveFrameMax, &len, &seq, 1000, extra, sizeof(extra));
            if (r < 0) break;
            if (r == 0) continue;
            char head[160];
            const int n = std::snprintf(head, sizeof(head),
                                        "--frame\r\nContent-Type: image/jpeg\r\nContent-Length: %u\r\n%s\r\n",
                                        static_cast<unsigned>(len), extra);
            if (httpd_resp_send_chunk(req, head, n) != ESP_OK ||
                httpd_resp_send_chunk(req, reinterpret_cast<const char*>(buf), static_cast<ssize_t>(len)) != ESP_OK ||
                httpd_resp_send_chunk(req, "\r\n", 2) != ESP_OK) {
                break;  // the client went
            }
        }
        httpd_resp_send_chunk(req, nullptr, 0);
        free(buf);
    }
    callbacks.live_end();
    httpd_req_async_handler_complete(req);
}

void liveWorker(void*)
{
    for (;;) {
        httpd_req_t* req = nullptr;
        if (xQueueReceive(s_live, &req, portMAX_DELAY) == pdTRUE && req) streamLive(req);
    }
}

void startLiveWorkers()
{
    s_live = xQueueCreate(kLiveWorkers, sizeof(httpd_req_t*));
    if (!s_live) {
        ESP_LOGE(TAG, "live view: no queue");
        return;
    }
    for (int i = 0; i < kLiveWorkers; ++i) {
        // Stacks in PSRAM: internal RAM is scarce on the head.
        if (xTaskCreatePinnedToCoreWithCaps(liveWorker, "live_view", 6144, nullptr, 1, nullptr, 1,
                                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
            ESP_LOGE(TAG, "live view: sender %d not started", i);
        }
    }
}

esp_err_t hCameraLive(httpd_req_t* req)
{
    if (!cameraKeyOk(req)) {
        ESP_LOGW(TAG, "camera: %s refused (no or wrong X-Camera-Key)", req->uri);
        return plainReply(req, "401 Unauthorized", "the camera needs its key");
    }
    if (!callbacks.live_begin || !callbacks.live_frame || !callbacks.live_end) return cameraRefused(req, 404);
    const int code = callbacks.live_begin();
    if (code != 200) return cameraRefused(req, code);
    httpd_req_t* copy = nullptr;
    if (httpd_req_async_handler_begin(req, &copy) != ESP_OK) {
        callbacks.live_end();
        return cameraRefused(req, 500);
    }
    // To a waiting sender (live_begin already limits the viewers to the senders there are).
    if (!s_live || xQueueSend(s_live, &copy, 0) != pdTRUE) {
        callbacks.live_end();
        httpd_req_async_handler_complete(copy);
        return ESP_FAIL;
    }
    return ESP_OK;
}

bool siteOpenRoute(const char* uri)
{
    return std::strncmp(uri, "/api/camera", 11) == 0 || std::strcmp(uri, "/api/screen.raw") == 0;
}

esp_err_t hStatus(httpd_req_t* r) { return queued(r, sendStatus); }

// GET /api/log (2026-12-07): the head's recent log as plain text, oldest first (lib/LogRing). X-Uptime-Ms
// is the head's clock when it was read, so the Pi can put the lines on its own clock.
esp_err_t hLog(httpd_req_t* req)
{
    constexpr size_t kMax = 32 * 1024;
    auto* buf = static_cast<char*>(heap_caps_malloc(kMax, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!buf) return httpd_resp_send_500(req);
    const size_t n = logring::read(buf, kMax);
    char up[16];
    std::snprintf(up, sizeof(up), "%lu", static_cast<unsigned long>(esp_timer_get_time() / 1000));
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "X-Uptime-Ms", up);
    const esp_err_t r = httpd_resp_send(req, buf, static_cast<ssize_t>(n));
    free(buf);
    return r;
}
esp_err_t hTrack(httpd_req_t* r) { return queued(r, postTrack); }
esp_err_t hHead(httpd_req_t* r) { return queued(r, postHead); }
esp_err_t hNetwork(httpd_req_t* r) { return queued(r, sendNetwork); }
esp_err_t hScan(httpd_req_t* r) { return queued(r, getScanWifi); }
esp_err_t hScanResults(httpd_req_t* r) { return queued(r, getScanResults); }
esp_err_t hSaveWifi(httpd_req_t* r) { return queued(r, postSaveWifi); }
esp_err_t hOrder(httpd_req_t* r) { return queued(r, postOrder); }
esp_err_t hForget(httpd_req_t* r) { return queued(r, postForget); }
esp_err_t hIp(httpd_req_t* r) { return queued(r, postIp); }
esp_err_t hAp(httpd_req_t* r) { return queued(r, postAp); }
esp_err_t hReboot(httpd_req_t* r) { return queued(r, postReboot); }
esp_err_t hForgetPi(httpd_req_t* r) { return queued(r, postForgetPi); }

const httpd_uri_t kRoutes[] = {
    {"/", HTTP_GET, nullptr, reinterpret_cast<void*>(hPage)},
    {"/index.html", HTTP_GET, nullptr, reinterpret_cast<void*>(hPage)},
    {"/style.css", HTTP_GET, nullptr, reinterpret_cast<void*>(hStyle)},
    {"/wifi-setup.html", HTTP_GET, nullptr, reinterpret_cast<void*>(hWifiPage)},
    {"/app.js", HTTP_GET, nullptr, reinterpret_cast<void*>(hAppJs)},
    {"/login", HTTP_GET, nullptr, nullptr},  // wa_guard answers these
    {"/login", HTTP_POST, nullptr, nullptr},
    {"/logout", HTTP_GET, nullptr, nullptr},
    {"/sso/*", HTTP_GET, nullptr, nullptr},
    {"/api/status", HTTP_GET, nullptr, reinterpret_cast<void*>(hStatus)},
    {"/api/log", HTTP_GET, nullptr, reinterpret_cast<void*>(hLog)},
    {"/api/track", HTTP_POST, nullptr, reinterpret_cast<void*>(hTrack)},
    {"/api/head", HTTP_POST, nullptr, reinterpret_cast<void*>(hHead)},
    {"/api/network", HTTP_GET, nullptr, reinterpret_cast<void*>(hNetwork)},
    {"/scanWifi", HTTP_GET, nullptr, reinterpret_cast<void*>(hScan)},
    {"/wifiScanResults", HTTP_GET, nullptr, reinterpret_cast<void*>(hScanResults)},
    {"/saveWiFi", HTTP_POST, nullptr, reinterpret_cast<void*>(hSaveWifi)},
    {"/api/network/order", HTTP_POST, nullptr, reinterpret_cast<void*>(hOrder)},
    {"/api/network/forget", HTTP_POST, nullptr, reinterpret_cast<void*>(hForget)},
    {"/api/network/ip", HTTP_POST, nullptr, reinterpret_cast<void*>(hIp)},
    {"/api/network/ap", HTTP_POST, nullptr, reinterpret_cast<void*>(hAp)},
    {"/api/pair/forget", HTTP_POST, nullptr, reinterpret_cast<void*>(hForgetPi)},
    {"/reboot", HTTP_POST, nullptr, reinterpret_cast<void*>(hReboot)},
    {"/api/camera.jpg", HTTP_GET, nullptr, reinterpret_cast<void*>(hCameraJpg)},
    {"/api/camera.mjpg", HTTP_GET, nullptr, reinterpret_cast<void*>(hCameraLive)},
    {"/api/screen.raw", HTTP_GET, nullptr, reinterpret_cast<void*>(hScreen)},
};
constexpr size_t kRouteCount = sizeof(kRoutes) / sizeof(kRoutes[0]);

esp_err_t registerRoutes(httpd_handle_t server)
{
    for (size_t i = 0; i < kRouteCount; ++i) {
        httpd_uri_t r = kRoutes[i];
        r.handler     = wa_guard;
        const esp_err_t err = httpd_register_uri_handler(server, &r);
        if (err != ESP_OK) return err;
    }
    return ESP_OK;
}

bool siteIsHttps(httpd_req_t* req) { return s_https && req->handle == s_https; }

const char* s_ota_password = "";

// A script with the head's OTA password (header X-OTA-Password) may read /api/status and /api/log without
// the login and over plain HTTP: diagnosing a head whose HTTPS does not work.
bool siteMaintenance(httpd_req_t* req)
{
    const bool diag = std::strncmp(req->uri, "/api/status", 11) == 0 || std::strncmp(req->uri, "/api/log", 8) == 0;
    if (!s_ota_password[0] || !diag) return false;
    char given[65] = "";
    if (httpd_req_get_hdr_value_str(req, "X-OTA-Password", given, sizeof(given)) != ESP_OK) return false;
    const size_t a = std::strlen(given), b = std::strlen(s_ota_password);
    unsigned diff  = static_cast<unsigned>(a ^ b);
    for (size_t i = 0; i < a && i < b; ++i) diff |= static_cast<unsigned>(given[i] ^ s_ota_password[i]);
    return diff == 0;
}
bool siteHttpsUp() { return s_https != nullptr; }

esp_err_t startHttps()
{
    if (!s_cert || !s_key) return ESP_ERR_INVALID_STATE;
    httpd_ssl_config_t cfg       = HTTPD_SSL_CONFIG_DEFAULT();
    cfg.httpd.max_open_sockets   = 4;  // 3 + the camera's live view (2026-12-06)
    cfg.httpd.max_uri_handlers   = kRouteCount + 2;
    cfg.httpd.stack_size         = 8192;  // TLS, PBKDF2 for a login; internal RAM is scarce
    cfg.httpd.lru_purge_enable   = true;
    cfg.httpd.uri_match_fn       = httpd_uri_match_wildcard;
    cfg.httpd.core_id            = 0;  // the network core: the face keeps core 1
    cfg.servercert               = s_cert;
    cfg.servercert_len           = s_cert_len;
    cfg.prvtkey_pem              = s_key;
    cfg.prvtkey_len              = s_key_len;
    cfg.port_insecure            = 0;
    cfg.transport_mode           = HTTPD_SSL_TRANSPORT_SECURE;
    esp_err_t err = httpd_ssl_start(&s_https, &cfg);
    if (err != ESP_OK) {
        s_https = nullptr;
        ESP_LOGE(TAG, "HTTPS did not start: %s", esp_err_to_name(err));
        return err;
    }
    err = registerRoutes(s_https);
    if (err != ESP_OK) {
        httpd_ssl_stop(s_https);
        s_https = nullptr;
    }
    return err;
}

}  // namespace

void WebPortal::begin(const char* device_id, const char* firmware, const PortalCallbacks& cb, WifiStore& nets,
                      WebSocketBridge& br, const char* ota_password)
{
    networks         = &nets;
    bridge           = &br;
    _device_id       = device_id;
    _firmware        = firmware;
    current_device   = device_id;
    current_firmware = firmware;
    callbacks        = cb;
    s_jobs           = xQueueCreate(4, sizeof(Job*));
    startLiveWorkers();
    wa_site_t site   = {};
    site.self           = "head";
    site.login_html     = kLoginHtml;
    site.login_html_len = std::strlen(kLoginHtml);
    site.is_https       = siteIsHttps;
    site.https_up       = siteHttpsUp;
    site.maintenance    = siteMaintenance;
    site.open_route     = siteOpenRoute;
    s_ota_password      = ota_password ? ota_password : "";
    wa_init(&site, ota_password);
}

void WebPortal::setTls(const uint8_t* cert, size_t cert_len, const uint8_t* key, size_t key_len)
{
    auto* c = static_cast<uint8_t*>(malloc(cert_len));
    auto* k = static_cast<uint8_t*>(malloc(key_len));
    if (!c || !k || !cert_len || !key_len) {
        free(c);
        free(k);
        return;
    }
    std::memcpy(c, cert, cert_len);
    std::memcpy(k, key, key_len);
    const bool running = s_https != nullptr;
    if (running) {
        httpd_ssl_stop(s_https);
        s_https = nullptr;
    }
    free(s_cert);
    free(s_key);
    s_cert = c, s_cert_len = cert_len;
    s_key = k, s_key_len = key_len;
    if (running) {
        ESP_LOGI(TAG, "HTTPS restarts with the new certificate");
        startHttps();
    }
}

void WebPortal::startServers()
{
    httpd_config_t cfg    = HTTPD_DEFAULT_CONFIG();
    cfg.max_open_sockets  = 2;
    cfg.max_uri_handlers  = kRouteCount + 2;
    cfg.stack_size        = 6144;  // redirects, and the maintenance status (4096 overflowed: a panic)
    cfg.lru_purge_enable  = true;
    cfg.uri_match_fn      = httpd_uri_match_wildcard;
    cfg.ctrl_port         = ESP_HTTPD_DEF_CTRL_PORT + 2;  // the HTTPS server has its own
    cfg.core_id           = 0;
    if (httpd_start(&s_http, &cfg) == ESP_OK && registerRoutes(s_http) != ESP_OK) {
        httpd_stop(s_http);
        s_http = nullptr;
    }
    if (startHttps() != ESP_OK) ESP_LOGW(TAG, "no HTTPS: the plain page serves everything");
    ESP_LOGI(TAG, "device console up (HTTPS %s)", s_https ? "on" : "off");
    _started = true;
}

void WebPortal::tick(const WebSocketBridge& br)
{
    current_status = br.status();
    if (!_started) {
        if (!current_status.wifi_connected) return;
        startServers();
    }
    Job* job = nullptr;
    while (s_jobs && xQueueReceive(s_jobs, &job, 0) == pdTRUE) {
        job->fn(*job);
        taskENTER_CRITICAL(&s_jobs_lock);
        const bool abandoned = job->abandoned;
        job->done            = true;
        taskEXIT_CRITICAL(&s_jobs_lock);
        if (abandoned) freeJob(job);
        else xSemaphoreGive(job->ready);
    }
    if (restart_at != 0 && static_cast<int32_t>(millis() - restart_at) >= 0) {
        ESP.restart();  // a Wi-Fi change: rejoin with it
    }
}

void WebPortal::setCameraKey(const char* key)
{
    char copy[sizeof(s_camera_key)] = "";
    if (key) std::snprintf(copy, sizeof(copy), "%s", key);  // outside the critical section
    taskENTER_CRITICAL(&s_camkey_lock);
    std::memcpy(s_camera_key, copy, sizeof(s_camera_key));
    taskEXIT_CRITICAL(&s_camkey_lock);
    std::memset(copy, 0, sizeof(copy));
}

bool WebPortal::cameraLocked()
{
    taskENTER_CRITICAL(&s_camkey_lock);
    const bool locked = s_camera_key[0] == '\0';
    taskEXIT_CRITICAL(&s_camkey_lock);
    return locked;
}
