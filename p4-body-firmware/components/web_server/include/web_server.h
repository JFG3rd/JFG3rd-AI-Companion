#pragma once

/* The body's device console: Wi-Fi setup portal, body settings, status.
 * Start after net_mgr_init(); works in both setup-AP and station mode.
 * Plain HTTP with no authentication, like SpectraLab-P4's: anything on the
 * LAN can reach it, so it never returns stored Wi-Fi passwords. The one
 * exception is the firmware upload, which needs the OTA password. */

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
} web_callbacks_t;

enum { WEB_OTA_RECEIVING = 0, WEB_OTA_DONE = 1, WEB_OTA_FAILED = 2 };

esp_err_t web_server_start(const web_callbacks_t *callbacks);

#ifdef __cplusplus
}
#endif
