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
} web_callbacks_t;

esp_err_t web_server_start(const web_callbacks_t *callbacks);

#ifdef __cplusplus
}
#endif
