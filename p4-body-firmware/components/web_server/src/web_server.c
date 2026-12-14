/* On-device HTTP server (the body's device console): Wi-Fi provisioning
 * portal, network and body settings, status API.
 *
 * Copied from SpectraLab-P4 (Apache-2.0, commit 9cf6571; see
 * components/README.md) and cut down: the calibration upload, SD file
 * browser, screenshot and analyzer config endpoints are gone; /api/status
 * and /api/settings are filled by the application through callbacks.
 *
 * All input is treated as hostile: body sizes are checked against
 * Content-Length BEFORE buffering, and every field is validated before it
 * is stored. */

#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "esp_log.h"
#include "esp_check.h"
#include "esp_timer.h"
#include "esp_http_server.h"
#include "esp_https_server.h"
#include "webauth_httpd.h"
#include "esp_system.h"
#include "cJSON.h"
#include "net_mgr.h"
#include "settings_mgr.h"
#include "web_server.h"
#include "log_ring.h"
#include "esp_ota_ops.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "web_server";

#define SAVEWIFI_MAX_BODY   256
#define SETTINGS_MAX_BODY   512
#define STATUS_MAX_BYTES    4096  /* ~1.1 KB in 2026-12; 1024 overflowed (500) as counters grew */
#define SAVEWIFI_MIN_INTERVAL_US  (500 * 1000)
#define SETTINGS_MIN_INTERVAL_US  (250 * 1000)   /* throttle flash-writing PUTs */
#define TIME_MAX_BODY             256
#define TIME_MIN_INTERVAL_US      (500 * 1000)

static httpd_handle_t s_server;  /* HTTPS (443); the pages */
static httpd_handle_t s_http;    /* plain HTTP (80): redirects, and the setup access point's portal */
static int64_t s_last_savewifi_us;
static int64_t s_last_settings_us;
static web_callbacks_t s_cb;

static esp_err_t send_too_many_requests(httpd_req_t *req, const char *msg)
{
    httpd_resp_set_status(req, "429 Too Many Requests");
    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_sendstr(req, msg ? msg : "Too many requests");
}

/* ── embedded assets (generated from web/ by tools/gen_web_assets.py) ── */
#include "web_assets.h"

static esp_err_t send_asset(httpd_req_t *req, const char *type,
                            const char *data, size_t len)
{
    httpd_resp_set_type(req, type);
    /* These pages are baked into the firmware, so they change on every update
     * — and without this a browser that has seen a page before keeps serving
     * its cached copy after a flash, making the update invisible. That is not
     * hypothetical: it silently hid a fixed download button behind a stale
     * page. We have no ETag/Last-Modified to revalidate against, so ask for
     * no storage at all; the assets are small and served over the LAN. */
    httpd_resp_set_hdr(req, "Cache-Control", "no-store, must-revalidate");
    return httpd_resp_send(req, data, len);
}

static esp_err_t index_get(httpd_req_t *req)
{ return send_asset(req, "text/html", index_html, index_html_len); }
static esp_err_t wifi_setup_get(httpd_req_t *req)
{ return send_asset(req, "text/html", wifi_setup_html, wifi_setup_html_len); }
static esp_err_t style_get(httpd_req_t *req)
{ return send_asset(req, "text/css", style_css, style_css_len); }
static esp_err_t app_js_get(httpd_req_t *req)
{ return send_asset(req, "application/javascript", app_js, app_js_len); }


/* ── WiFi endpoints (contract of wifi-setup.html) ─────────────── */

static esp_err_t scan_wifi_get(httpd_req_t *req)
{
    net_mgr_start_scan();
    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_sendstr(req, "OK");
}

static esp_err_t scan_results_get(httpd_req_t *req)
{
    static char names[20][NET_SSID_MAX];
    static int8_t rssi[20];
    bool in_progress = false;
    int n = net_mgr_get_scan_results(names, rssi, 20, &in_progress);

    /* Self-heal: if nothing is cached and no scan is running, kick one off
     * so the very first poll after page load populates the list — the page
     * no longer has to have explicitly started a scan first. */
    if (n == 0 && !in_progress) {
        if (net_mgr_start_scan() == ESP_OK) in_progress = true;
    }

    cJSON *root = cJSON_CreateObject();
    cJSON *arr  = cJSON_AddArrayToObject(root, "ssids");
    for (int i = 0; i < n; i++)
        cJSON_AddItemToArray(arr, cJSON_CreateString(names[i]));
    /* The same networks with their signal, for "in range" on the saved list. */
    cJSON *nets = cJSON_AddArrayToObject(root, "networks");
    for (int i = 0; nets && i < n; i++) {
        cJSON *e = cJSON_CreateObject();
        if (!e) break;
        cJSON_AddStringToObject(e, "ssid", names[i]);
        cJSON_AddNumberToObject(e, "rssi", rssi[i]);
        cJSON_AddItemToArray(nets, e);
    }
    cJSON_AddBoolToObject(root, "inProgress", in_progress);

    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!out) return httpd_resp_send_500(req);

    httpd_resp_set_type(req, "application/json");
    esp_err_t r = httpd_resp_sendstr(req, out);
    free(out);
    return r;
}

static esp_err_t save_wifi_post(httpd_req_t *req)
{
    int64_t now = esp_timer_get_time();
    if (now - s_last_savewifi_us < SAVEWIFI_MIN_INTERVAL_US) {
        return send_too_many_requests(req, "Too many requests");
    }

    if (req->content_len == 0 || req->content_len > SAVEWIFI_MAX_BODY) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Bad body size");
    }
    char body[SAVEWIFI_MAX_BODY + 1];
    int got = 0;
    while (got < (int)req->content_len) {
        int r = httpd_req_recv(req, body + got, req->content_len - got);
        if (r <= 0) return ESP_FAIL;
        got += r;
    }
    body[got] = '\0';

    cJSON *root = cJSON_Parse(body);
    if (!root) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Bad JSON");
    }
    const cJSON *ssid = cJSON_GetObjectItem(root, "ssid");
    const cJSON *pass = cJSON_GetObjectItem(root, "password");
    esp_err_t err = ESP_ERR_INVALID_ARG;
    if (cJSON_IsString(ssid) && ssid->valuestring[0])
        err = net_mgr_save_credentials(ssid->valuestring,
                                       cJSON_IsString(pass) ? pass->valuestring : "");
    cJSON_Delete(root);

    if (err != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid credentials");
    }
    s_last_savewifi_us = now;
    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_sendstr(req, "WiFi credentials saved.");
}


/* ── status API ───────────────────────────────────────────────── */

/* GET /api/status: a JSON object written by the application (body state,
 * network, Pi link). The page polls it, so it must never block. */
static esp_err_t status_get(httpd_req_t *req)
{
    char *buf = malloc(STATUS_MAX_BYTES);
    if (!buf) return httpd_resp_send_500(req);
    size_t n = s_cb.status ? s_cb.status(buf, STATUS_MAX_BYTES) : 0;
    if (n == 0) {
        ESP_LOGE(TAG, "/api/status: the status did not fit in %d bytes", STATUS_MAX_BYTES);
        free(buf);
        return httpd_resp_send_500(req);
    }
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t r = httpd_resp_send(req, buf, n);
    free(buf);
    return r;
}

/* ── body settings ────────────────────────────────────────────────
 *
 * GET  /api/settings  {"pi_host","pi_port","rotation","brightness","show_status"}
 * PUT  /api/settings  any subset of the same fields
 *
 * PUT validates every field it receives and refuses the whole request on the
 * first bad one, rather than storing a silently clamped value. Brightness,
 * the status overlay and the Pi address apply live; rotation at next boot. */

static void settings_to_json(cJSON *o, const body_settings_t *s)
{
    cJSON_AddStringToObject(o, "pi_host", s->pi_host);
    cJSON_AddNumberToObject(o, "pi_port", s->pi_port);
    cJSON_AddNumberToObject(o, "rotation", s->rotation);
    cJSON_AddNumberToObject(o, "brightness", s->brightness);
    cJSON_AddBoolToObject(o, "show_status", s->show_status);
}

static esp_err_t settings_get(httpd_req_t *req)
{
    body_settings_t s;
    if (!s_cb.get_settings) return httpd_resp_send_500(req);
    s_cb.get_settings(&s);

    cJSON *root = cJSON_CreateObject();
    if (!root) return httpd_resp_send_500(req);
    settings_to_json(root, &s);
    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!out) return httpd_resp_send_500(req);
    httpd_resp_set_type(req, "application/json");
    esp_err_t r = httpd_resp_sendstr(req, out);
    free(out);
    return r;
}

static esp_err_t settings_put(httpd_req_t *req)
{
    int64_t now = esp_timer_get_time();
    if (now - s_last_settings_us < SETTINGS_MIN_INTERVAL_US)
        return send_too_many_requests(req, "Slow down");
    s_last_settings_us = now;

    if (!s_cb.get_settings || !s_cb.settings_changed) return httpd_resp_send_500(req);
    if (req->content_len <= 0 || req->content_len > SETTINGS_MAX_BODY)
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Bad body size");

    char body[SETTINGS_MAX_BODY + 1];
    int got = 0;
    while (got < (int)req->content_len) {
        int r = httpd_req_recv(req, body + got, req->content_len - got);
        if (r <= 0) return ESP_FAIL;
        got += r;
    }
    body[got] = '\0';

    cJSON *root = cJSON_Parse(body);
    if (!root || !cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
    }

    body_settings_t s;
    s_cb.get_settings(&s);
    const uint16_t old_rotation = s.rotation;
    const char *fail = NULL;

    const cJSON *j = cJSON_GetObjectItem(root, "pi_host");
    if (j) {
        if (!cJSON_IsString(j)) fail = "pi_host must be a string";
        else if (j->valuestring[0] && !settings_mgr_host_valid(j->valuestring))
            fail = "pi_host: use an IP address or host name (letters, digits, '.', '-')";
        else strlcpy(s.pi_host, j->valuestring, sizeof(s.pi_host));
    }
    j = cJSON_GetObjectItem(root, "pi_port");
    if (!fail && j) {
        if (!cJSON_IsNumber(j) || j->valuedouble < 1 || j->valuedouble > 65535)
            fail = "pi_port must be 1..65535";
        else s.pi_port = (uint16_t)j->valuedouble;
    }
    j = cJSON_GetObjectItem(root, "rotation");
    if (!fail && j) {
        const int v = cJSON_IsNumber(j) ? (int)j->valuedouble : -1;
        if (v != 0 && v != 90 && v != 180 && v != 270) fail = "rotation must be 0, 90, 180 or 270";
        else s.rotation = (uint16_t)v;
    }
    j = cJSON_GetObjectItem(root, "brightness");
    if (!fail && j) {
        if (!cJSON_IsNumber(j) || j->valuedouble < 5 || j->valuedouble > 100)
            fail = "brightness must be 5..100";
        else s.brightness = (uint8_t)j->valuedouble;
    }
    j = cJSON_GetObjectItem(root, "show_status");
    if (!fail && j) {
        if (!cJSON_IsBool(j)) fail = "show_status must be true or false";
        else s.show_status = cJSON_IsTrue(j);
    }
    cJSON_Delete(root);

    if (fail) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, fail);
    if (settings_mgr_save(&s) != ESP_OK)
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Could not save");
    s_cb.settings_changed(&s);

    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_sendstr(req, s.rotation != old_rotation
        ? "Saved. The new rotation applies after a restart."
        : "Saved.");
}

/* ── device restart ───────────────────────────────────────────────
 * A plain reboot. Useful when a rejoin to a known network stalls or never
 * completes (the ESP-Hosted C6 link occasionally times out) — a fresh boot
 * re-runs the join from scratch and usually recovers. Nothing is erased;
 * saved WiFi credentials and settings are untouched. The reboot is deferred
 * ~1.2 s so the HTTP response can flush to the browser first. */

static esp_timer_handle_t s_reboot_timer;

static void reboot_timer_cb(void *arg)
{
    (void)arg;
    ESP_LOGW(TAG, "restart requested via web — rebooting");
    esp_restart();
}

/* ── per-network IP configuration ─────────────────────────────────
 *
 * Mirrors the on-device IP settings screen, minus the saved passwords: this
 * portal is plain HTTP with no authentication, so anything on the LAN can
 * reach it and stored Wi-Fi keys must not travel over it.
 */

#define NETWORK_MAX_BODY        512
#define NETWORK_MIN_INTERVAL_US (500 * 1000)
#define ARP_PROBE_MS            2000

static int64_t s_last_network_us;

static void add_ip(cJSON *o, const char *key, uint32_t ip)
{
    char buf[16];
    snprintf(buf, sizeof(buf), "%u.%u.%u.%u",
             (unsigned)((ip >> 24) & 0xFF), (unsigned)((ip >> 16) & 0xFF),
             (unsigned)((ip >> 8) & 0xFF),  (unsigned)(ip & 0xFF));
    cJSON_AddStringToObject(o, key, ip ? buf : "");
}

static bool parse_ip(const char *s, uint32_t *out)
{
    unsigned a, b, c, d;
    char tail;
    if (!s || sscanf(s, "%u.%u.%u.%u%c", &a, &b, &c, &d, &tail) != 4) return false;
    if (a > 255 || b > 255 || c > 255 || d > 255) return false;
    *out = ((uint32_t)a << 24) | ((uint32_t)b << 16) | ((uint32_t)c << 8) | (uint32_t)d;
    return true;
}

static esp_err_t network_get(httpd_req_t *req)
{
    cJSON *root = cJSON_CreateObject();
    if (!root) return httpd_resp_send_500(req);

    char ssid[NET_SSID_MAX] = "";
    net_link_state_t st = net_mgr_get_link_state(ssid, sizeof(ssid));

    /* What this device is and can do: the Wi-Fi page is shared with the head. */
    cJSON_AddStringToObject(root, "device", "body display");
    cJSON_AddNumberToObject(root, "max", NET_MAX_KNOWN);
    cJSON_AddBoolToObject(root, "ap_mode", true);
    cJSON_AddBoolToObject(root, "connected", st == NET_LINK_STA_UP);
    cJSON_AddStringToObject(root, "mode",
        net_mgr_get_mode() == NET_MODE_AP ? "ap" : "auto");
    cJSON_AddStringToObject(root, "ssid", ssid);
    cJSON_AddStringToObject(root, "hostname", net_mgr_get_mdns_host());
    add_ip(root, "ip",      net_mgr_get_sta_ip());
    add_ip(root, "netmask", net_mgr_get_sta_netmask());
    add_ip(root, "gateway", net_mgr_get_sta_gateway());

    cJSON *arr = cJSON_AddArrayToObject(root, "saved");
    for (int i = 0; arr && i < NET_MAX_KNOWN; i++) {
        char         s[NET_SSID_MAX];
        net_ip_cfg_t ipc;
        /* Password intentionally not requested — see the note above. */
        if (net_mgr_get_network(i, s, sizeof(s), NULL, 0, &ipc) != ESP_OK) break;

        cJSON *e = cJSON_CreateObject();
        if (!e) break;
        cJSON_AddStringToObject(e, "ssid", s);
        cJSON_AddBoolToObject(e, "static", ipc.use_static);
        add_ip(e, "ip",      ipc.ip);
        add_ip(e, "netmask", ipc.netmask);
        add_ip(e, "gateway", ipc.gateway);
        add_ip(e, "dns",     ipc.dns);
        cJSON_AddItemToArray(arr, e);
    }

    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!out) return httpd_resp_send_500(req);
    httpd_resp_set_type(req, "application/json");
    esp_err_t r = httpd_resp_sendstr(req, out);
    free(out);
    return r;
}

/* esp_http_server's httpd_err_code_t has no 409, and "address already taken"
 * is exactly what 409 is for — the page keys off it to distinguish a clash
 * from a malformed field. */
static esp_err_t send_conflict(httpd_req_t *req, const char *msg)
{
    httpd_resp_set_status(req, "409 Conflict");
    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_sendstr(req, msg);
}

/* POST /api/network/mode  {"mode": "auto"|"ap"}
 *
 * Reboots to apply: the mode decides what happens during net_mgr_init(), so
 * switching live would mean tearing down and rebuilding the whole Wi-Fi stack
 * mid-flight for no benefit. */
/* Read a small JSON body and return the string field "ssid" (copied into out). */
static esp_err_t read_ssid_body(httpd_req_t *req, char *out, size_t out_len, int *index)
{
    if (req->content_len <= 0 || req->content_len > NETWORK_MAX_BODY) return ESP_ERR_INVALID_SIZE;
    char body[NETWORK_MAX_BODY + 1];
    int received = httpd_req_recv(req, body, req->content_len);
    if (received <= 0) return ESP_FAIL;
    body[received] = '\0';
    cJSON *root = cJSON_Parse(body);
    if (!root) return ESP_ERR_INVALID_ARG;
    const cJSON *j = cJSON_GetObjectItem(root, "ssid");
    const cJSON *k = cJSON_GetObjectItem(root, "index");
    esp_err_t err = ESP_ERR_INVALID_ARG;
    if (cJSON_IsString(j) && j->valuestring[0] && strlen(j->valuestring) < out_len) {
        strlcpy(out, j->valuestring, out_len);
        if (index) *index = cJSON_IsNumber(k) ? k->valueint : -1;
        err = ESP_OK;
    }
    cJSON_Delete(root);
    return err;
}

/* POST /api/network/order {"ssid","index"}: move a saved network to that place
 * (0 = preferred). Applies from the next join; no restart. */
static esp_err_t network_order_post(httpd_req_t *req)
{
    char ssid[NET_SSID_MAX];
    int index = -1;
    if (read_ssid_body(req, ssid, sizeof(ssid), &index) != ESP_OK || index < 0)
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Expected {\"ssid\", \"index\"}");
    esp_err_t err = net_mgr_move_network(ssid, index);
    if (err == ESP_ERR_NOT_FOUND) return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Not a saved network");
    if (err != ESP_OK) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Could not save");
    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_sendstr(req, "Order saved. It applies the next time the body joins a network.");
}

/* POST /api/network/forget {"ssid"}: remove a saved network (password and
 * address). The current connection stays until the next join. */
static esp_err_t network_forget_post(httpd_req_t *req)
{
    char ssid[NET_SSID_MAX];
    if (read_ssid_body(req, ssid, sizeof(ssid), NULL) != ESP_OK)
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Expected {\"ssid\"}");
    esp_err_t err = net_mgr_forget_network(ssid);
    if (err == ESP_ERR_NOT_FOUND) return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Not a saved network");
    if (err != ESP_OK) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Could not save");
    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_sendstr(req, "Network forgotten.");
}

static esp_err_t network_mode_post(httpd_req_t *req)
{
    if (req->content_len <= 0 || req->content_len > NETWORK_MAX_BODY)
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Body too large");

    char body[NETWORK_MAX_BODY + 1];
    int received = httpd_req_recv(req, body, req->content_len);
    if (received <= 0) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Read failed");
    body[received] = '\0';

    cJSON *root = cJSON_Parse(body);
    if (!root) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");

    const cJSON *j = cJSON_GetObjectItem(root, "mode");
    bool want_ap  = cJSON_IsString(j) && strcmp(j->valuestring, "ap")   == 0;
    bool want_auto= cJSON_IsString(j) && strcmp(j->valuestring, "auto") == 0;
    cJSON_Delete(root);

    if (!want_ap && !want_auto)
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "mode must be \"auto\" or \"ap\"");

    if (net_mgr_set_mode(want_ap ? NET_MODE_AP : NET_MODE_AUTO) != ESP_OK)
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Could not save");

    httpd_resp_set_type(req, "text/plain");
    esp_err_t r = httpd_resp_sendstr(req,
        want_ap ? "Access-point mode saved. Restarting — then join the "
                  "StackChan-Body network shown on the body display."
                : "Auto mode saved. Restarting — the body will rejoin your network.");

    if (!s_reboot_timer) {
        const esp_timer_create_args_t targs = {
            .callback = reboot_timer_cb, .name = "web_reboot",
        };
        esp_timer_create(&targs, &s_reboot_timer);
    }
    if (s_reboot_timer) esp_timer_start_once(s_reboot_timer, 1200 * 1000);
    else                esp_restart();
    return r;
}

static esp_err_t network_ip_post(httpd_req_t *req)
{
    int64_t now = esp_timer_get_time();
    if (now - s_last_network_us < NETWORK_MIN_INTERVAL_US)
        return send_too_many_requests(req, "Slow down");
    s_last_network_us = now;

    if (req->content_len <= 0 || req->content_len > NETWORK_MAX_BODY)
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Body too large");

    char body[NETWORK_MAX_BODY + 1];
    int received = httpd_req_recv(req, body, req->content_len);
    if (received <= 0) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Read failed");
    body[received] = '\0';

    cJSON *root = cJSON_Parse(body);
    if (!root) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");

    /* Everything needed after the JSON is freed, copied out up front. */
    char         ssid[NET_SSID_MAX] = "";
    net_ip_cfg_t cfg   = { 0 };
    bool         ok    = false;
    bool         clash = false;
    const char  *fail  = NULL;

    const cJSON *j_ssid = cJSON_GetObjectItem(root, "ssid");
    if (!cJSON_IsString(j_ssid) || j_ssid->valuestring[0] == '\0') {
        fail = "Missing ssid";
    } else {
        strlcpy(ssid, j_ssid->valuestring, sizeof(ssid));
        cfg.use_static = cJSON_IsTrue(cJSON_GetObjectItem(root, "static"));

        if (cfg.use_static) {
            static const char *keys[4] = { "ip", "netmask", "gateway", "dns" };
            uint32_t          *dst[4]  = { &cfg.ip, &cfg.netmask, &cfg.gateway, &cfg.dns };
            ok = true;
            for (int i = 0; i < 4 && ok; i++) {
                const cJSON *v = cJSON_GetObjectItem(root, keys[i]);
                const char  *s = cJSON_IsString(v) ? v->valuestring : "";
                /* DNS is the only optional field; blank means "use the gateway". */
                if (i == 3 && s[0] == '\0') { *dst[i] = 0; continue; }
                if (!parse_ip(s, dst[i])) {
                    fail = "Invalid address (expected a.b.c.d)";
                    ok   = false;
                }
            }
        } else {
            ok = true;   /* DHCP: no addresses to validate */
        }
    }
    cJSON_Delete(root);

    if (!ok) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, fail);

    /* Same check the on-device form does, and with the same caveat: a
     * powered-off device still owns its address but will not answer, so a pass
     * is not proof the address is free. Blocking the httpd task for the probe
     * is fine — unlike LVGL, this is the request's own thread. */
    if (cfg.use_static && net_mgr_is_sta_connected() &&
        net_mgr_ip_in_use(cfg.ip, ARP_PROBE_MS)) {
        clash = true;
    }
    if (clash)
        return send_conflict(req, "That address is already answering on this network");

    if (net_mgr_set_network_ip(ssid, &cfg) != ESP_OK)
        return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND,
                                   "No saved network with that name");

    char msg[160];
    snprintf(msg, sizeof(msg), "Saved for '%s'. Restarting to apply the change...", ssid);

    httpd_resp_set_type(req, "text/plain");
    esp_err_t r = httpd_resp_sendstr(req, msg);

    /* Addressing only takes effect on the next join, so reboot — after the
     * response has flushed, exactly like /saveWiFi does. */
    if (!s_reboot_timer) {
        const esp_timer_create_args_t targs = {
            .callback = reboot_timer_cb, .name = "web_reboot",
        };
        esp_timer_create(&targs, &s_reboot_timer);
    }
    if (s_reboot_timer) esp_timer_start_once(s_reboot_timer, 1200 * 1000);
    else                esp_restart();
    return r;
}

/* POST /api/time  {"epoch": <unix seconds>}
 *
 * The browser fallback for boards with no route to an NTP server.
 * net_mgr_set_time() refuses a browser clock once SNTP has supplied one, so a
 * machine with a skewed clock cannot degrade a good sync. (SpectraLab's "tz"
 * field is not supported: the body keeps UTC.) */
static int64_t s_last_time_us;

static esp_err_t time_post(httpd_req_t *req)
{
    int64_t now = esp_timer_get_time();
    if (now - s_last_time_us < TIME_MIN_INTERVAL_US)
        return send_too_many_requests(req, "Slow down");
    s_last_time_us = now;

    if (req->content_len <= 0 || req->content_len > TIME_MAX_BODY)
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Bad body size");

    char body[TIME_MAX_BODY + 1];
    int received = httpd_req_recv(req, body, req->content_len);
    if (received <= 0) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Read failed");
    body[received] = '\0';

    cJSON *root = cJSON_Parse(body);
    if (!root) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");

    int64_t epoch = 0;
    const cJSON *j_ep = cJSON_GetObjectItem(root, "epoch");
    if (cJSON_IsNumber(j_ep)) epoch = (int64_t)j_ep->valuedouble;
    cJSON_Delete(root);

    bool clock_set = false;
    if (epoch > 0 && net_mgr_set_time(epoch, NET_TIME_BROWSER) == ESP_OK)
        clock_set = true;

    const char *msg = clock_set ? "Clock set from browser." : "Clock already set; kept.";
    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_sendstr(req, msg);
}

/* Catch-all, registered LAST so it is a true fallback.
 *
 * esp_http_server returns the first handler whose URI matches, walking the
 * list in registration order, so a trailing "/*" cannot shadow an exact route
 * or the earlier /api/download/* wildcard.
 *
 * Only redirects while the access point is up. In station mode an unknown URL
 * must still 404 — otherwise every typo silently becomes a redirect, and a
 * missing asset looks like a working page. */
static esp_err_t catch_all_get(httpd_req_t *req)
{
    char ssid[NET_SSID_MAX];
    if (net_mgr_get_link_state(ssid, sizeof(ssid)) != NET_LINK_AP_UP)
        return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Not found");

    /* 302 to the portal. This is what the OS captive-portal detector sees
     * when it probes /generate_204, /hotspot-detect.html or /ncsi.txt: one
     * handler covers every platform's URL, so no per-OS endpoints are needed. */
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, NULL, 0);
}

static esp_err_t reboot_post(httpd_req_t *req)
{
    if (!s_reboot_timer) {
        const esp_timer_create_args_t targs = {
            .callback = reboot_timer_cb, .name = "web_reboot",
        };
        esp_timer_create(&targs, &s_reboot_timer);
    }
    httpd_resp_set_type(req, "text/plain");
    esp_err_t r = httpd_resp_sendstr(req, "Restarting the device now...");
    if (s_reboot_timer) esp_timer_start_once(s_reboot_timer, 1200 * 1000);
    else                esp_restart();   /* timer alloc failed: reboot immediately */
    return r;
}

/* ── firmware upload (OTA) ────────────────────────────────────── */

#define OTA_CHUNK              4096
#define OTA_FAIL_LOCKOUT_US    (3 * 1000 * 1000)  /* after a wrong password */

static bool s_ota_busy;
static int64_t s_ota_fail_us;

static void ota_progress(int state, size_t got, size_t total)
{
    if (s_cb.ota_progress) s_cb.ota_progress(state, got, total);
}

static bool same_secret(const char *a, const char *b)
{
    /* Length leaks, contents do not. */
    size_t la = strlen(a), lb = strlen(b);
    unsigned diff = (unsigned)(la ^ lb);
    for (size_t i = 0; i < la && i < lb; i++) diff |= (unsigned)(a[i] ^ b[i]);
    return diff == 0;
}

static esp_err_t ota_reply(httpd_req_t *req, const char *status, const char *msg)
{
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_sendstr(req, msg);
}

/* POST /api/ota, the raw application image (.pio/build/<env>/firmware.bin) as
 * the body, X-OTA-Password header. Written into the other app slot, checked
 * (esp_ota_end verifies the image, chip and revision), made the boot slot,
 * then the board restarts. The new image must reach Wi-Fi within 90 s or the
 * bootloader goes back to this one (App: rollback). */
static esp_err_t ota_post(httpd_req_t *req)
{
    const char *want = s_cb.ota_password;
    if (!want || !want[0]) {
        return ota_reply(req, "403 Forbidden", "Firmware upload is off: no OTA_PASSWORD in include/secrets.h.");
    }
    const int64_t now = esp_timer_get_time();
    if (s_ota_fail_us && now - s_ota_fail_us < OTA_FAIL_LOCKOUT_US) {
        return send_too_many_requests(req, "Wrong password just now; wait a few seconds.");
    }
    char given[65] = "";
    if (httpd_req_get_hdr_value_str(req, "X-OTA-Password", given, sizeof(given)) != ESP_OK ||
        !same_secret(given, want)) {
        s_ota_fail_us = now;
        ESP_LOGW(TAG, "OTA refused: wrong or missing password");
        return ota_reply(req, "401 Unauthorized", "Wrong or missing OTA password.");
    }
    const esp_partition_t *slot = esp_ota_get_next_update_partition(NULL);
    if (!slot) return ota_reply(req, "500 Internal Server Error", "No OTA slot in the partition table.");
    const size_t total = req->content_len;
    if (total < 1024 || total > slot->size) {
        return ota_reply(req, "413 Payload Too Large", "The image is empty or larger than the app slot.");
    }
    if (s_ota_busy) return ota_reply(req, "409 Conflict", "An upload is already running.");
    s_ota_busy = true;

    char *buf = malloc(OTA_CHUNK);
    esp_ota_handle_t ota = 0;
    esp_err_t err = buf ? esp_ota_begin(slot, total, &ota) : ESP_ERR_NO_MEM;
    if (err != ESP_OK) {
        free(buf);
        s_ota_busy = false;
        ESP_LOGE(TAG, "OTA begin: %s", esp_err_to_name(err));
        return ota_reply(req, "500 Internal Server Error", esp_err_to_name(err));
    }
    ESP_LOGW(TAG, "OTA: receiving %u bytes into %s", (unsigned)total, slot->label);
    ota_progress(WEB_OTA_RECEIVING, 0, total);
    size_t got = 0, reported = 0;
    int timeouts = 0;
    while (got < total) {
        const size_t want_n = total - got < OTA_CHUNK ? total - got : OTA_CHUNK;
        int n = httpd_req_recv(req, buf, want_n);
        if (n == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 5) continue;
        if (n <= 0) {
            err = ESP_FAIL;
            break;
        }
        timeouts = 0;
        err = esp_ota_write(ota, buf, (size_t)n);
        if (err != ESP_OK) break;
        got += (size_t)n;
        if (got - reported >= total / 100) {  /* about once per percent */
            reported = got;
            ota_progress(WEB_OTA_RECEIVING, got, total);
        }
    }
    free(buf);
    if (err != ESP_OK) {
        esp_ota_abort(ota);
        s_ota_busy = false;
        ESP_LOGE(TAG, "OTA: failed after %u bytes: %s", (unsigned)got, esp_err_to_name(err));
        ota_progress(WEB_OTA_FAILED, got, total);
        return ota_reply(req, "500 Internal Server Error", "Upload broke off; the running firmware stays.");
    }
    err = esp_ota_end(ota);
    if (err == ESP_OK) err = esp_ota_set_boot_partition(slot);
    if (err != ESP_OK) {
        s_ota_busy = false;
        ESP_LOGE(TAG, "OTA: image refused: %s", esp_err_to_name(err));
        ota_progress(WEB_OTA_FAILED, got, total);
        return ota_reply(req, "400 Bad Request",
                         err == ESP_ERR_OTA_VALIDATE_FAILED ? "Not a valid image for this board; nothing changed."
                                                            : esp_err_to_name(err));
    }
    ESP_LOGW(TAG, "OTA: %u bytes written to %s; restarting", (unsigned)got, slot->label);
    ota_progress(WEB_OTA_DONE, got, total);
    esp_err_t r = ota_reply(req, "200 OK", "Firmware accepted. The body restarts now and is back in about 15 s.");
    if (!s_reboot_timer) {
        const esp_timer_create_args_t targs = { .callback = reboot_timer_cb, .name = "web_reboot" };
        esp_timer_create(&targs, &s_reboot_timer);
    }
    if (s_reboot_timer) esp_timer_start_once(s_reboot_timer, 1200 * 1000);
    else                esp_restart();
    return r;
}

/* GET /api/log: the last part of the log as plain text, oldest first. */
#define LOG_REPLY_MAX  (16 * 1024)
static esp_err_t log_get(httpd_req_t *req)
{
    char *buf = heap_caps_malloc(LOG_REPLY_MAX, MALLOC_CAP_SPIRAM);
    if (!buf) return ota_reply(req, "503 Service Unavailable", "no memory");
    const size_t n = log_ring_read(buf, LOG_REPLY_MAX);
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t r = httpd_resp_send(req, buf, (ssize_t)n);
    free(buf);
    return r;
}

/* ── the camera key ───────────────────────────────────────────── */

static char s_camera_key[33];  /* 32 hex digits + NUL; empty = no key yet */
static portMUX_TYPE s_camera_key_lock = portMUX_INITIALIZER_UNLOCKED;

void web_server_set_camera_key(const char *key)
{
    char copy[33] = {0};
    if (key && strlen(key) == 32) memcpy(copy, key, 32);
    taskENTER_CRITICAL(&s_camera_key_lock);
    memcpy(s_camera_key, copy, sizeof(s_camera_key));
    taskEXIT_CRITICAL(&s_camera_key_lock);
}

bool web_server_camera_locked(void)
{
    taskENTER_CRITICAL(&s_camera_key_lock);
    const bool set = s_camera_key[0] != '\0';
    taskEXIT_CRITICAL(&s_camera_key_lock);
    return set;
}

/* The request's X-Camera-Key matches (compared in constant time); no key set: never. */
static bool camera_key_ok(httpd_req_t *req)
{
    char want[33];
    taskENTER_CRITICAL(&s_camera_key_lock);
    memcpy(want, s_camera_key, sizeof(want));
    taskEXIT_CRITICAL(&s_camera_key_lock);
    char got[40] = {0};
    if (want[0] == '\0' || httpd_req_get_hdr_value_str(req, "X-Camera-Key", got, sizeof(got)) != ESP_OK ||
        strlen(got) != 32) {
        return false;
    }
    unsigned diff = 0;
    for (int i = 0; i < 32; ++i) diff |= (unsigned)(got[i] ^ want[i]);
    return diff == 0;
}

static esp_err_t camera_refused(httpd_req_t *req)
{
    ESP_LOGW(TAG, "camera: %s refused (no or wrong X-Camera-Key)", req->uri);
    return ota_reply(req, "401 Unauthorized", "the camera needs its key");
}

/* GET /api/camera.jpg: a picture from the body camera, for the Pi (what is this? / scan). */
static esp_err_t camera_get(httpd_req_t *req)
{
    if (!camera_key_ok(req)) return camera_refused(req);
    if (!s_cb.camera_take) return ota_reply(req, "404 Not Found", "no camera");
    const uint8_t *jpeg = NULL;
    size_t len = 0;
    int aim = 0;
    char query[32], val[8];
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK &&
        httpd_query_key_value(query, "aim", val, sizeof(val)) == ESP_OK) {
        aim = atoi(val);
    }
    const int code = s_cb.camera_take(aim, &jpeg, &len);
    if (code == 403) return ota_reply(req, "403 Forbidden", "privacy is on");
    if (code == 503) return ota_reply(req, "503 Service Unavailable", "no camera, or it is busy");
    if (code != 200 || !jpeg) return ota_reply(req, "500 Internal Server Error", "the picture failed");
    httpd_resp_set_type(req, "image/jpeg");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t r = httpd_resp_send(req, (const char *)jpeg, (ssize_t)len);
    if (s_cb.camera_done) s_cb.camera_done();
    return r;
}

/* GET /api/screen.raw: the screen for the Pi's combined screenshot (2026-12-13), behind the camera key.
 * "JFGS", width, height (u16 LE), format 1 (RGB565 little-endian), rotation, 2 reserved; the pixels. */
#define SCREEN_HEADER 12
#define SCREEN_CAP    (1024 * 600 * 2)
static esp_err_t screen_get(httpd_req_t *req)
{
    if (!camera_key_ok(req)) {
        ESP_LOGW(TAG, "screen: refused (no or wrong X-Camera-Key)");
        return ota_reply(req, "401 Unauthorized", "the screen needs the camera key");
    }
    if (!s_cb.screen_grab) return ota_reply(req, "404 Not Found", "no screenshots");
    uint8_t *buf = heap_caps_malloc(SCREEN_HEADER + SCREEN_CAP, MALLOC_CAP_SPIRAM);
    if (!buf) return ota_reply(req, "503 Service Unavailable", "no memory for the screen");
    int w = 0, h = 0, rot = 0, head_x = 0;
    const int code = s_cb.screen_grab(buf + SCREEN_HEADER, SCREEN_CAP, &w, &h, &rot, &head_x);
    esp_err_t r;
    if (code == 200 && w > 0 && h > 0 && (size_t)w * h * 2 <= SCREEN_CAP) {
        const uint8_t head[SCREEN_HEADER] = {'J', 'F', 'G', 'S', (uint8_t)w, (uint8_t)(w >> 8), (uint8_t)h,
                                             (uint8_t)(h >> 8), 1, (uint8_t)(rot & 3), (uint8_t)head_x,
                                             (uint8_t)(head_x >> 8)};
        memcpy(buf, head, SCREEN_HEADER);
        httpd_resp_set_type(req, "application/octet-stream");
        httpd_resp_set_hdr(req, "Cache-Control", "no-store");
        r = httpd_resp_send(req, (const char *)buf, (ssize_t)(SCREEN_HEADER + (size_t)w * h * 2));
        ESP_LOGI(TAG, "screen: %dx%d sent", w, h);
    } else {
        r = ota_reply(req, "503 Service Unavailable", "the screen could not be read");
    }
    heap_caps_free(buf);
    return r;
}

/* GET /api/camera/size?set=1920x1080: the photo resolution. */
static esp_err_t camera_size_get(httpd_req_t *req)
{
    if (!camera_key_ok(req)) return camera_refused(req);
    if (!s_cb.camera_size) return ota_reply(req, "404 Not Found", "no camera");
    char query[32], val[16];
    int w = 0, h = 0;
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK ||
        httpd_query_key_value(query, "set", val, sizeof(val)) != ESP_OK || sscanf(val, "%dx%d", &w, &h) != 2) {
        return ota_reply(req, "400 Bad Request", "set=WIDTHxHEIGHT");
    }
    if (s_cb.camera_size(w, h) != 200) return ota_reply(req, "400 Bad Request", "the camera has no such size");
    return ota_reply(req, "200 OK", "ok");
}

/* GET /api/camera.mjpg: the live view, served from its own task (an async request), so the
 * console, the photo route and OTA keep working while someone watches. Ends when the client goes,
 * after LIVE_MAX_US, or with privacy. */
#define LIVE_FRAME_MAX  (256 * 1024)
#define LIVE_MAX_US     (5LL * 60 * 1000000)

static void live_task(void *arg)
{
    httpd_req_t *req = (httpd_req_t *)arg;
    uint8_t *buf = heap_caps_malloc(LIVE_FRAME_MAX, MALLOC_CAP_SPIRAM);
    const int64_t until = esp_timer_get_time() + LIVE_MAX_US;
    uint32_t seq = 0;
    if (buf) {
        httpd_resp_set_type(req, "multipart/x-mixed-replace; boundary=frame");
        httpd_resp_set_hdr(req, "Cache-Control", "no-store");
        while (esp_timer_get_time() < until) {
            size_t len = 0;
            const int r = s_cb.live_frame(buf, LIVE_FRAME_MAX, &len, &seq, 1000);
            if (r < 0) break;
            if (r == 0) continue;
            char head[96];
            const int n = snprintf(head, sizeof(head),
                                   "--frame\r\nContent-Type: image/jpeg\r\nContent-Length: %u\r\n\r\n",
                                   (unsigned)len);
            if (httpd_resp_send_chunk(req, head, n) != ESP_OK ||
                httpd_resp_send_chunk(req, (const char *)buf, (ssize_t)len) != ESP_OK ||
                httpd_resp_send_chunk(req, "\r\n", 2) != ESP_OK) {
                break;  /* the client went */
            }
        }
        httpd_resp_send_chunk(req, NULL, 0);
        free(buf);
    }
    s_cb.live_end();
    httpd_req_async_handler_complete(req);
    vTaskDelete(NULL);
}

static esp_err_t live_get(httpd_req_t *req)
{
    if (!camera_key_ok(req)) return camera_refused(req);
    if (!s_cb.live_begin) return ota_reply(req, "404 Not Found", "no camera");
    const int code = s_cb.live_begin();
    if (code == 403) return ota_reply(req, "403 Forbidden", "privacy is on");
    if (code != 200) return ota_reply(req, "503 Service Unavailable", "no camera, or two viewers already");
    httpd_req_t *copy = NULL;
    if (httpd_req_async_handler_begin(req, &copy) != ESP_OK) {
        s_cb.live_end();
        return ota_reply(req, "500 Internal Server Error", "no memory");
    }
    if (xTaskCreate(live_task, "live_view", 6144, copy, 2, NULL) != pdPASS) {
        s_cb.live_end();
        httpd_req_async_handler_complete(copy);
        return ESP_FAIL;
    }
    return ESP_OK;
}

/* ── the login (M1.4): shared/firmware/WebAuth/webauth_httpd ──── */

static bool s_auth_ready;

static bool site_is_https(httpd_req_t *req) { return s_server && req->handle == s_server; }
static bool site_https_up(void) { return s_server != NULL; }

static bool site_ap_mode(void)
{
    char ssid[NET_SSID_MAX];
    return net_mgr_get_link_state(ssid, sizeof(ssid)) == NET_LINK_AP_UP;
}

/* Their own check: the camera key (the Pi), the OTA password (tools/body_ota.sh). */
static bool site_open_route(const char *uri)
{
    return strncmp(uri, "/api/camera", 11) == 0 || strcmp(uri, "/api/ota") == 0 ||
           strcmp(uri, "/api/screen.raw") == 0;
}

static bool same_secret(const char *a, const char *b);

/* tools/body_ota.sh and the like: the upload, the log and the status with the OTA password in the header
 * (X-OTA-Password), over plain HTTP too, as the upload always worked. Wrong passwords count for the
 * upload's lockout. */
static bool site_maintenance(httpd_req_t *req)
{
    const char *want = s_cb.ota_password;
    if (!want || !want[0]) return false;
    if (strcmp(req->uri, "/api/ota") != 0 && strncmp(req->uri, "/api/log", 8) != 0 &&
        strncmp(req->uri, "/api/status", 11) != 0) {
        return false;
    }
    char given[65] = "";
    return httpd_req_get_hdr_value_str(req, "X-OTA-Password", given, sizeof(given)) == ESP_OK &&
           same_secret(given, want);
}

void web_server_auth_init(const char *ota_password)
{
    s_auth_ready = true;
    const wa_site_t site = {
        .self = "body", .login_html = login_html, .login_html_len = login_html_len,
        .is_https = site_is_https, .https_up = site_https_up, .ap_mode = site_ap_mode,
        .open_route = site_open_route, .maintenance = site_maintenance,
    };
    wa_init(&site, ota_password);
}

bool web_server_set_auth(uint32_t gen, const char *key_hex, const char *salt_hex, uint32_t rounds,
                         const char *hash_hex)
{
    return wa_set_auth(gen, key_hex, salt_hex, rounds, hash_hex);
}

void web_server_set_peers(const char *panel, const char *head, const char *body) { wa_set_peers(panel, head, body); }
bool web_server_auth_shared(void) { return wa_shared(); }

static esp_err_t pair_forget_post(httpd_req_t *req)
{
    if (!s_cb.forget_pi) return ota_reply(req, "404 Not Found", "not available");
    s_cb.forget_pi();
    return ota_reply(req, "200 OK", "Forgot the Pi: the body asks to pair again (accept it on Companion Control).");
}

/* ── server ───────────────────────────────────────────────────── */

static uint8_t *s_tls_cert, *s_tls_key;
static size_t s_tls_cert_len, s_tls_key_len;

static const httpd_uri_t s_routes[] = {
    { .uri = "/",                .method = HTTP_GET,  .user_ctx = index_get },
    { .uri = "/index.html",      .method = HTTP_GET,  .user_ctx = index_get },
    { .uri = "/wifi-setup.html", .method = HTTP_GET,  .user_ctx = wifi_setup_get },
    { .uri = "/style.css",       .method = HTTP_GET,  .user_ctx = style_get },
    { .uri = "/app.js",          .method = HTTP_GET,  .user_ctx = app_js_get },
    { .uri = "/login",           .method = HTTP_GET,  .user_ctx = NULL },  /* wa_guard answers these */
    { .uri = "/login",           .method = HTTP_POST, .user_ctx = NULL },
    { .uri = "/logout",          .method = HTTP_GET,  .user_ctx = NULL },
    { .uri = "/sso/*",           .method = HTTP_GET,  .user_ctx = NULL },
    { .uri = "/scanWifi",        .method = HTTP_GET,  .user_ctx = scan_wifi_get },
    { .uri = "/wifiScanResults", .method = HTTP_GET,  .user_ctx = scan_results_get },
    { .uri = "/saveWiFi",        .method = HTTP_POST, .user_ctx = save_wifi_post },
    { .uri = "/api/status",      .method = HTTP_GET,  .user_ctx = status_get },
    { .uri = "/api/settings",    .method = HTTP_GET,  .user_ctx = settings_get },
    { .uri = "/api/settings",    .method = HTTP_PUT,  .user_ctx = settings_put },
    { .uri = "/api/network",     .method = HTTP_GET,  .user_ctx = network_get },
    { .uri = "/api/network/ip",  .method = HTTP_POST, .user_ctx = network_ip_post },
    { .uri = "/api/network/mode",.method = HTTP_POST, .user_ctx = network_mode_post },
    { .uri = "/api/network/order", .method = HTTP_POST, .user_ctx = network_order_post },
    { .uri = "/api/network/forget", .method = HTTP_POST, .user_ctx = network_forget_post },
    { .uri = "/api/pair/forget", .method = HTTP_POST, .user_ctx = pair_forget_post },
    { .uri = "/api/time",        .method = HTTP_POST, .user_ctx = time_post },
    { .uri = "/reboot",          .method = HTTP_POST, .user_ctx = reboot_post },
    { .uri = "/api/ota",         .method = HTTP_POST, .user_ctx = ota_post },
    { .uri = "/api/log",         .method = HTTP_GET,  .user_ctx = log_get },
    { .uri = "/api/camera.jpg",  .method = HTTP_GET,  .user_ctx = camera_get },
    { .uri = "/api/camera.mjpg", .method = HTTP_GET,  .user_ctx = live_get },
    { .uri = "/api/camera/size", .method = HTTP_GET,  .user_ctx = camera_size_get },
    { .uri = "/api/screen.raw",  .method = HTTP_GET,  .user_ctx = screen_get },
    /* MUST stay last — see catch_all_get(). */
    { .uri = "/*",               .method = HTTP_GET,  .user_ctx = catch_all_get },
};
#define ROUTES (sizeof(s_routes) / sizeof(s_routes[0]))

static esp_err_t register_routes(httpd_handle_t server)
{
    for (size_t i = 0; i < ROUTES; i++) {
        httpd_uri_t r = s_routes[i];
        r.handler = wa_guard;
        esp_err_t err = httpd_register_uri_handler(server, &r);
        if (err != ESP_OK) return err;
    }
    return ESP_OK;
}

static esp_err_t start_https(void)
{
    if (!s_tls_cert || !s_tls_key) return ESP_ERR_INVALID_STATE;
    httpd_ssl_config_t cfg = HTTPD_SSL_CONFIG_DEFAULT();
    cfg.httpd.max_open_sockets = 5;
    cfg.httpd.max_uri_handlers = ROUTES + 2;
    cfg.httpd.stack_size       = 8192;  /* TLS and PBKDF2 on top of the handlers; internal RAM is scarce */
    cfg.httpd.lru_purge_enable = true;
    cfg.httpd.uri_match_fn     = httpd_uri_match_wildcard;
    cfg.servercert             = s_tls_cert;
    cfg.servercert_len         = s_tls_cert_len;
    cfg.prvtkey_pem            = s_tls_key;
    cfg.prvtkey_len            = s_tls_key_len;
    cfg.port_insecure          = 0;  /* plain HTTP is our own server (s_http) */
    cfg.transport_mode         = HTTPD_SSL_TRANSPORT_SECURE;
    esp_err_t err = httpd_ssl_start(&s_server, &cfg);
    if (err != ESP_OK) {
        s_server = NULL;
        ESP_LOGE(TAG, "HTTPS did not start: %s", esp_err_to_name(err));
        return err;
    }
    err = register_routes(s_server);
    if (err != ESP_OK) {
        httpd_ssl_stop(s_server);
        s_server = NULL;
    }
    return err;
}

esp_err_t web_server_set_tls(const uint8_t *cert, size_t cert_len, const uint8_t *key, size_t key_len)
{
    uint8_t *c = malloc(cert_len), *k = malloc(key_len);
    if (!c || !k || !cert_len || !key_len) {
        free(c);
        free(k);
        return ESP_ERR_NO_MEM;
    }
    memcpy(c, cert, cert_len);
    memcpy(k, key, key_len);
    const bool running = s_server != NULL;
    if (running) {
        httpd_ssl_stop(s_server);
        s_server = NULL;
    }
    free(s_tls_cert);
    free(s_tls_key);
    s_tls_cert = c, s_tls_cert_len = cert_len;
    s_tls_key = k, s_tls_key_len = key_len;
    if (running) {
        ESP_LOGI(TAG, "HTTPS restarts with the new certificate");
        return start_https();
    }
    return ESP_OK;
}

esp_err_t web_server_start(const web_callbacks_t *callbacks)
{
    if (s_http) return ESP_OK;
    if (callbacks) s_cb = *callbacks;
    if (!s_auth_ready) web_server_auth_init(s_cb.ota_password);

    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.max_open_sockets  = 4;
    cfg.max_uri_handlers  = ROUTES + 2;  /* default 8 silently drops routes past #8 */
    cfg.stack_size        = 6144;  /* mostly redirects (all of it only in the setup AP); internal RAM is scarce */
    cfg.lru_purge_enable  = true;
    cfg.ctrl_port         = ESP_HTTPD_DEF_CTRL_PORT + 2;  /* the HTTPS server has its own */
    /* Wildcard matching for the "/*" catch-all; it also ignores query
     * strings, which the default matcher would 404. */
    cfg.uri_match_fn      = httpd_uri_match_wildcard;

    ESP_RETURN_ON_ERROR(httpd_start(&s_http, &cfg), TAG, "httpd_start failed");
    esp_err_t err = register_routes(s_http);
    if (err != ESP_OK) {
        httpd_stop(s_http);
        s_http = NULL;
        ESP_RETURN_ON_ERROR(err, TAG, "uri handler registration failed");
    }
    if (start_https() != ESP_OK) ESP_LOGW(TAG, "no HTTPS: the plain page serves everything");

    ESP_LOGI(TAG, "web server up (%u routes, HTTPS %s)", (unsigned)ROUTES, s_server ? "on" : "off");
    return ESP_OK;
}
