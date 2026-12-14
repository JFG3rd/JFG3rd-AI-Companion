#pragma once

/* The body's device console: Wi-Fi setup portal, body settings, status.
 * Start after net_mgr_init(); works in both setup-AP and station mode.
 *
 * M1.4 (2026-12-05): HTTPS on 443 with the body's certificate from the robot CA (self-signed until
 * paired); port 80 only redirects, except in the setup access point (the captive portal needs plain
 * HTTP). Every page and API needs the login (shared/firmware/WebAuth: one login for the panel, the
 * head's and the body's pages; /login, /sso/...), except: the camera routes (the camera key from the
 * Pi), the firmware upload (the OTA password), the login page itself. It never returns stored Wi-Fi
 * passwords. */

#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"
#include "settings_mgr.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    /* Write a JSON object into buf (at most cap bytes, NUL included) and
     * return its length, or 0 on failure. Runs in the httpd task: copy a
     * snapshot, never block. */
    size_t (*status)(char *buf, size_t cap);
    /* Copy the current settings into *out. */
    void (*get_settings)(body_settings_t *out);
    /* Called after /api/settings stored new values. Must not block. */
    void (*settings_changed)(const body_settings_t *s);
    /* Firmware upload (POST /api/ota) needs this in the X-OTA-Password header;
     * NULL or "" turns the upload off. */
    const char *ota_password;
    /* Firmware upload progress, for the screen: RECEIVING with the bytes so far
     * (at the start and every few percent), then DONE (restarting) or FAILED
     * (the running firmware stays). Runs in the httpd task; must not block.
     * May be NULL. */
    void (*ota_progress)(int state, size_t got, size_t total);
    /* GET /api/camera.jpg[?aim=N]: take a picture, after N seconds of the viewfinder on the body
     * (0-5). Blocks (runs in the httpd task). Returns 200 with *jpeg/*len set (valid until
     * camera_done()), 403 (privacy), 503 (no camera, busy) or 500. May be NULL (no camera). */
    int (*camera_take)(int aim_s, const uint8_t **jpeg, size_t *len);
    void (*camera_done)(void);
    /* GET /api/camera.mjpg: the live view (multipart JPEG, its own task per client). live_begin
     * returns 200, 403 (privacy) or 503 (no camera, two clients already); live_frame copies the
     * newest frame newer than *seq (1), times out (0) or ends the view (-1). May be NULL. */
    int (*live_begin)(void);
    void (*live_end)(void);
    int (*live_frame)(uint8_t *dst, size_t cap, size_t *len, uint32_t *seq, uint32_t timeout_ms);
    /* GET /api/camera/size?set=WxH: the photo resolution (one of /api/status camera_sizes; saved on
     * the body, applied when the camera next starts). 200, or 400 for a size it does not have. */
    int (*camera_size)(int w, int h);
    /* POST /api/pair/forget: forget the Pi (its CA, this body's certificate) and pair again. May be NULL. */
    void (*forget_pi)(void);
    /* GET /api/screen.raw (2026-12-13, the Pi's combined screenshot; camera key): the display as it is,
     * RGB565 little-endian into dst (cap bytes); *rot: quarter turns clockwise to show it upright. 200, or
     * 503 (no display), 504 (the display was busy). May be NULL. */
    /* The screen's pixels (RGB565 LE), its size, the quarter turns to show it upright, and the x in the upright
     * picture where the head sits above its top edge (the neck's middle; 0 = none). */
    int (*screen_grab)(uint8_t *dst, size_t cap, int *w, int *h, int *rot, int *head_x);
} web_callbacks_t;

enum { WEB_OTA_RECEIVING = 0, WEB_OTA_DONE = 1, WEB_OTA_FAILED = 2 };

esp_err_t web_server_start(const web_callbacks_t *callbacks);

/* The camera key (2026-12-05): every camera route (/api/camera.jpg, /api/camera.mjpg,
 * /api/camera/size) needs the header X-Camera-Key with it, else 401. The Pi sends it (camera_key);
 * the app saves it and sets it here. Empty (no key yet): the camera answers 401 to everyone. */
void web_server_set_camera_key(const char *key);
bool web_server_camera_locked(void);  /* a key is set */

/* The HTTPS certificate and key (DER; copied). Before web_server_start(), or later: the HTTPS server
 * then restarts with them (a renewed certificate). */
esp_err_t web_server_set_tls(const uint8_t *cert, size_t cert_len, const uint8_t *key, size_t key_len);

/* The login (M1.4). At start: the OTA password (the maintenance login) and a key of this run. Then
 * the Pi's settings (auth_config, hex as sent) and the three page addresses ("" when unknown). */
void web_server_auth_init(const char *ota_password);
bool web_server_set_auth(uint32_t gen, const char *key_hex, const char *salt_hex, uint32_t rounds,
                         const char *hash_hex);
void web_server_set_peers(const char *panel, const char *head, const char *body);
bool web_server_auth_shared(void);  /* the Pi's settings are in use */

#ifdef __cplusplus
}
#endif
