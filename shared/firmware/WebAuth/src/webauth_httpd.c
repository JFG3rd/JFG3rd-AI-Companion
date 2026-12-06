/* webauth_httpd: see webauth_httpd.h. */
#include "webauth_httpd.h"

#if defined(ESP_PLATFORM)

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "cJSON.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "webauth.h"

static const char *TAG = "webauth";

static webauth_t s_auth;
static wa_site_t s_site;
static SemaphoreHandle_t s_auth_lock;
static char s_peer_panel[64], s_peer_head[64], s_peer_body[64];
#define LOGIN_MAX_BODY 256

static void auth_lock(void)   { if (s_auth_lock) xSemaphoreTake(s_auth_lock, portMAX_DELAY); }
static void auth_unlock(void) { if (s_auth_lock) xSemaphoreGive(s_auth_lock); }

void wa_init(const wa_site_t *site, const char *ota_password)
{
    if (site) s_site = *site;
    if (!s_auth_lock) s_auth_lock = xSemaphoreCreateMutex();
    uint8_t key[32];
    esp_fill_random(key, sizeof(key));  /* the key of this run, until the Pi's settings come */
    auth_lock();
    webauth_init(&s_auth, ota_password, key);
    auth_unlock();
}

bool wa_set_auth(uint32_t gen, const char *key_hex, const char *salt_hex, uint32_t rounds,
                         const char *hash_hex)
{
    auth_lock();
    const bool ok = webauth_set_shared(&s_auth, gen, key_hex, salt_hex, rounds, hash_hex);
    auth_unlock();
    return ok;
}

void wa_set_peers(const char *panel, const char *head, const char *body)
{
    auth_lock();
    snprintf(s_peer_panel, sizeof(s_peer_panel), "%s", panel ? panel : "");
    snprintf(s_peer_head, sizeof(s_peer_head), "%s", head ? head : "");
    snprintf(s_peer_body, sizeof(s_peer_body), "%s", body ? body : "");
    auth_unlock();
}

bool wa_shared(void)
{
    auth_lock();
    const bool shared = s_auth.shared;
    auth_unlock();
    return shared;
}

static int64_t wall_clock(void)
{
    const time_t now = time(NULL);
    return now >= WEBAUTH_TIME_KNOWN ? (int64_t)now : 0;
}

static bool is_https(httpd_req_t *req) { return s_site.is_https && s_site.is_https(req); }
static bool ap_mode(void) { return s_site.ap_mode && s_site.ap_mode(); }

static esp_err_t reply(httpd_req_t *req, const char *status, const char *msg)
{
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_sendstr(req, msg);
}

static void header(httpd_req_t *req, const char *name, char *out, size_t cap)
{
    out[0] = '\0';
    if (httpd_req_get_hdr_value_len(req, name) >= cap) return;  /* too long: treated as absent */
    if (httpd_req_get_hdr_value_str(req, name, out, cap) != ESP_OK) out[0] = '\0';
}

bool wa_logged_in(httpd_req_t *req)
{
    char cookies[512], token[WEBAUTH_TOKEN_MAX];
    header(req, "Cookie", cookies, sizeof(cookies));
    if (!webauth_cookie(cookies, token, sizeof(token))) return false;
    auth_lock();
    const bool ok = webauth_valid_session(&s_auth, token, wall_clock());
    auth_unlock();
    return ok;
}

static esp_err_t redirect(httpd_req_t *req, const char *status, const char *location, const char *cookie)
{
    httpd_resp_set_status(req, status);
    httpd_resp_set_hdr(req, "Location", location);
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    if (cookie) httpd_resp_set_hdr(req, "Set-Cookie", cookie);
    return httpd_resp_send(req, NULL, 0);
}

/* A query value (URL-decoded in place); "" when absent. */
static void query_value(httpd_req_t *req, const char *key, char *out, size_t cap)
{
    out[0] = '\0';
    char query[400];
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK) return;
    if (httpd_query_key_value(query, key, out, cap) != ESP_OK) { out[0] = '\0'; return; }
    char *w = out;
    for (const char *r = out; *r; ++r) {
        if (*r == '%' && r[1] && r[2]) {
            char hex[3] = {r[1], r[2], 0};
            *w++ = (char)strtol(hex, NULL, 16);
            r += 2;
        } else {
            *w++ = *r == '+' ? ' ' : *r;
        }
    }
    *w = '\0';
}

static void url_encode(const char *in, char *out, size_t cap)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t o = 0;
    for (; *in && o + 4 < cap; ++in) {
        const unsigned char c = (unsigned char)*in;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || strchr("-._~/", c)) {
            out[o++] = (char)c;
        } else {
            out[o++] = '%'; out[o++] = hex[c >> 4]; out[o++] = hex[c & 15];
        }
    }
    out[o] = '\0';
}

/* The session cookie for a fresh login (Secure over HTTPS). */
static void session_cookie(httpd_req_t *req, char *out, size_t cap)
{
    uint8_t nonce[8];
    esp_fill_random(nonce, sizeof(nonce));
    char token[WEBAUTH_TOKEN_MAX] = "";
    auth_lock();
    webauth_make(&s_auth, token, sizeof(token), false, wall_clock(), WEBAUTH_SESSION_S, NULL, nonce);
    auth_unlock();
    snprintf(out, cap, WEBAUTH_COOKIE "=%s; Path=/; Max-Age=%u; HttpOnly; SameSite=Lax%s", token,
             (unsigned)WEBAUTH_SESSION_S, is_https(req) ? "; Secure" : "");
}

static const char *peer_url(const char *role)
{
    if (!role) return "";
    if (strcmp(role, "panel") == 0) return s_peer_panel;
    if (strcmp(role, "head") == 0) return s_peer_head;
    if (strcmp(role, "body") == 0) return s_peer_body;
    return "";
}

/* A ticket for a peer page, as the redirect to its /sso/accept. */
static bool ticket_location(const char *peer, const char *next, char *out, size_t cap)
{
    const char *host = strstr(peer, "://");
    host = host ? host + 3 : peer;
    char host_only[64];
    snprintf(host_only, sizeof(host_only), "%.*s", (int)strcspn(host, "/"), host);
    uint8_t nonce[8];
    esp_fill_random(nonce, sizeof(nonce));
    char ticket[WEBAUTH_TOKEN_MAX], enc_ticket[WEBAUTH_TOKEN_MAX * 3], enc_next[256];
    auth_lock();
    const bool ok = webauth_make(&s_auth, ticket, sizeof(ticket), true, wall_clock(), WEBAUTH_TICKET_S, host_only,
                                 nonce);
    auth_unlock();
    if (!ok) return false;
    url_encode(ticket, enc_ticket, sizeof(enc_ticket));
    url_encode(next, enc_next, sizeof(enc_next));
    snprintf(out, cap, "%s/sso/accept?t=%s&next=%s", peer, enc_ticket, enc_next);
    return true;
}

static esp_err_t login_post(httpd_req_t *req)
{
    if (req->content_len == 0 || req->content_len > LOGIN_MAX_BODY)
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Bad body size");
    char body[LOGIN_MAX_BODY + 1];
    int got = 0;
    while (got < (int)req->content_len) {
        int r = httpd_req_recv(req, body + got, req->content_len - got);
        if (r <= 0) return ESP_FAIL;
        got += r;
    }
    body[got] = '\0';
    cJSON *root = cJSON_Parse(body);
    const cJSON *pw = root ? cJSON_GetObjectItem(root, "password") : NULL;
    webauth_result_t result = WEBAUTH_WRONG;
    if (cJSON_IsString(pw)) {
        auth_lock();
        result = webauth_check_password(&s_auth, pw->valuestring, esp_timer_get_time() / 1000);
        auth_unlock();
    }
    cJSON_Delete(root);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    if (result != WEBAUTH_OK) {
        if (result == WEBAUTH_WRONG) ESP_LOGW(TAG, "login: a wrong password");
        vTaskDelay(pdMS_TO_TICKS(400));
        return httpd_resp_sendstr(req, result == WEBAUTH_WAIT ? "{\"ok\":false,\"why\":\"wait\"}"
                                                              : "{\"ok\":false,\"why\":\"wrong\"}");
    }
    char cookie[300];
    session_cookie(req, cookie, sizeof(cookie));
    httpd_resp_set_hdr(req, "Set-Cookie", cookie);
    ESP_LOGI(TAG, "login: logged in");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

static esp_err_t sso_get(httpd_req_t *req)
{
    char path[24];
    snprintf(path, sizeof(path), "%.*s", (int)strcspn(req->uri, "?"), req->uri);
    char next_raw[200], next[200], host[64];
    query_value(req, "next", next_raw, sizeof(next_raw));
    webauth_safe_next(next_raw, next, sizeof(next));
    header(req, "Host", host, sizeof(host));

    if (strcmp(path, "/sso/ping") == 0) {
        httpd_resp_set_status(req, "204 No Content");
        httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
        return httpd_resp_send(req, NULL, 0);
    }
    if (strcmp(path, "/sso/peers") == 0) {
        cJSON *root = cJSON_CreateObject();
        cJSON_AddStringToObject(root, "self", s_site.self ? s_site.self : "device");
        cJSON *peers = cJSON_AddObjectToObject(root, "peers");
        auth_lock();
        if (s_peer_panel[0]) cJSON_AddStringToObject(peers, "panel", s_peer_panel);
        if (s_peer_head[0]) cJSON_AddStringToObject(peers, "head", s_peer_head);
        if (s_peer_body[0]) cJSON_AddStringToObject(peers, "body", s_peer_body);
        cJSON_AddBoolToObject(root, "shared", s_auth.shared);
        auth_unlock();
        cJSON_AddStringToObject(root, "login", "post");
        char *out = cJSON_PrintUnformatted(root);
        cJSON_Delete(root);
        if (!out) return httpd_resp_send_500(req);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_set_hdr(req, "Cache-Control", "no-store");
        esp_err_t r = httpd_resp_sendstr(req, out);
        free(out);
        return r;
    }
    if (strcmp(path, "/sso/accept") == 0) {
        char ticket[WEBAUTH_TOKEN_MAX];
        query_value(req, "t", ticket, sizeof(ticket));
        auth_lock();
        const bool ok = webauth_accept_ticket(&s_auth, ticket, host, wall_clock());
        auth_unlock();
        if (ok) {
            char cookie[300];
            session_cookie(req, cookie, sizeof(cookie));
            return redirect(req, "302 Found", next, cookie);
        }
        char where[260], enc[230];
        url_encode(next, enc, sizeof(enc));
        snprintf(where, sizeof(where), "/login?failed=1&next=%s", enc);
        return redirect(req, "302 Found", where, NULL);
    }
    if (strcmp(path, "/sso/go") == 0 || strcmp(path, "/sso/check") == 0) {
        const bool go = path[5] == 'g';
        char role[8], tried_in[40];
        query_value(req, go ? "to" : "back", role, sizeof(role));
        query_value(req, "tried", tried_in, sizeof(tried_in));
        char peer[64];
        auth_lock();
        snprintf(peer, sizeof(peer), "%s", peer_url(role));
        auth_unlock();
        if (!peer[0]) return reply(req, "404 Not Found", "that page is not connected");
        char where[1024];
        if (wa_logged_in(req)) {
            if (!ticket_location(peer, next, where, sizeof(where))) return httpd_resp_send_500(req);
            return redirect(req, "302 Found", where, NULL);
        }
        char enc[230];
        url_encode(next, enc, sizeof(enc));
        if (go) {
            snprintf(where, sizeof(where), "/login?next=%s", enc);
        } else {
            for (char *c = tried_in; *c; ++c)
                if (!((*c >= 'a' && *c <= 'z') || *c == ',')) *c = '\0';
            snprintf(where, sizeof(where), "%s/login?tried=%s%s%s&next=%s", peer, tried_in,
                     tried_in[0] ? "," : "", s_site.self ? s_site.self : "", enc);
        }
        return redirect(req, "302 Found", where, NULL);
    }
    return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Not found");
}

static esp_err_t logout_get(httpd_req_t *req)
{
    return redirect(req, "302 Found", "/login?out=1",
                    WEBAUTH_COOKIE "=; Path=/; Max-Age=0; HttpOnly; SameSite=Lax");
}

/* Every route goes through here: plain HTTP to HTTPS (except the setup access point), the login,
 * the Origin of POSTs and PUTs; then the route's own handler (user_ctx). */
static esp_err_t login_get(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, s_site.login_html, (ssize_t)s_site.login_html_len);
}

static bool starts(const char *uri, const char *path)
{
    const size_t n = strlen(path);
    return strncmp(uri, path, n) == 0 && (uri[n] == '\0' || uri[n] == '?');
}

esp_err_t wa_guard(httpd_req_t *req)
{
    esp_err_t (*handler)(httpd_req_t *) = (esp_err_t (*)(httpd_req_t *))req->user_ctx;
    const bool own = starts(req->uri, "/login") || starts(req->uri, "/logout") || strncmp(req->uri, "/sso/", 5) == 0;
    const bool open = own || starts(req->uri, "/style.css") || (s_site.open_route && s_site.open_route(req->uri));
    if (handler && s_site.maintenance && s_site.maintenance(req)) return handler(req);
    if (!is_https(req) && s_site.https_up && s_site.https_up() && !ap_mode()) {
        char host[64], where[600];
        header(req, "Host", host, sizeof(host));
        host[strcspn(host, ":")] = '\0';
        if (!host[0]) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "No host");
        snprintf(where, sizeof(where), "https://%s%s", host, req->uri);
        return redirect(req, "301 Moved Permanently", where, NULL);
    }
    if (req->method == HTTP_POST || req->method == HTTP_PUT) {
        char origin[96], host[64];
        header(req, "Origin", origin, sizeof(origin));
        header(req, "Host", host, sizeof(host));
        if (!webauth_same_origin(origin, host)) {
            ESP_LOGW(TAG, "refused %s from another site (%s)", req->uri, origin);
            return reply(req, "403 Forbidden", "not from this page");
        }
    }
    if (own) {
        if (starts(req->uri, "/login")) return req->method == HTTP_POST ? login_post(req) : login_get(req);
        if (starts(req->uri, "/logout")) return logout_get(req);
        return sso_get(req);
    }
    if (!open && !wa_logged_in(req)) {
        const char *u = req->uri;
        const bool page = req->method == HTTP_GET && (strcmp(u, "/") == 0 || strncmp(u, "/index.html", 11) == 0 ||
                                                      strncmp(u, "/wifi-setup.html", 16) == 0 || u[1] == '?');
        if (page) {
            char where[260], enc[230];
            url_encode(u, enc, sizeof(enc));
            snprintf(where, sizeof(where), "/login?next=%s", enc);
            return redirect(req, "302 Found", where, NULL);
        }
        if (ap_mode() && handler && req->method == HTTP_GET && strncmp(u, "/api/", 5) != 0) {
            return handler(req);  /* the captive portal's probes (catch-all) */
        }
        return reply(req, "401 Unauthorized", "log in first");
    }
    if (!handler) return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Not found");
    return handler(req);
}


#endif /* ESP_PLATFORM */
