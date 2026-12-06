/* webauth_httpd: the login of a device page on ESP-IDF's HTTP(S) server, shared by the head and the
 * body (M1.4, 2026-12-05). The same routes and behaviour as the Pi's panel (web/server.py):
 *
 *   GET  /login         the login page (shared/web/login.html)
 *   POST /login         {"password"} -> {"ok"} with the session cookie, or {"ok":false,"why"}
 *   GET  /logout        clears this page's cookie
 *   GET  /sso/ping      204, for the login page's "does that page answer?"
 *   GET  /sso/peers     {"self","peers","login":"post","shared"}
 *   GET  /sso/accept    ?t=<ticket>&next=  -> the cookie, then next
 *   GET  /sso/go        ?to=<role>&next=   -> that page's /sso/accept with a ticket (logged in here)
 *   GET  /sso/check     ?back=<role>&tried=&next= -> back with a ticket, or back to its /login (tried)
 *
 * Register every route of the site with .handler = wa_guard and .user_ctx = its own handler (NULL for
 * the routes above, which wa_guard answers itself). wa_guard redirects plain HTTP to HTTPS (except in
 * a setup access point), checks the Origin of POSTs and PUTs, and wants the login everywhere but
 * the open routes the site names.
 */
#pragma once

#if defined(ESP_PLATFORM)

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "esp_http_server.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *self;                    /* "head" | "body" */
    const char *login_html;              /* the login page */
    size_t login_html_len;
    bool (*is_https)(httpd_req_t *req);  /* the request came over HTTPS */
    bool (*https_up)(void);              /* the HTTPS server runs (else plain HTTP serves everything) */
    bool (*ap_mode)(void);               /* a setup access point is up (plain HTTP serves it); may be NULL */
    bool (*open_route)(const char *uri); /* routes with their own check (camera key, OTA password); may be NULL */
    /* A maintenance request (a script with the device's OTA password, e.g. the upload): neither the login
     * nor the HTTPS redirect; may be NULL. */
    bool (*maintenance)(httpd_req_t *req);
} wa_site_t;

/* At start: the site, the OTA password (the maintenance login) and a key of this run. */
void wa_init(const wa_site_t *site, const char *ota_password);
/* The Pi's settings (auth_config, hex as sent). False if malformed (nothing changes). */
bool wa_set_auth(uint32_t gen, const char *key_hex, const char *salt_hex, uint32_t rounds, const char *hash_hex);
void wa_set_peers(const char *panel, const char *head, const char *body);
bool wa_shared(void);
bool wa_logged_in(httpd_req_t *req);

/* The handler for every route (see above). */
esp_err_t wa_guard(httpd_req_t *req);

#ifdef __cplusplus
}
#endif

#endif /* ESP_PLATFORM */
