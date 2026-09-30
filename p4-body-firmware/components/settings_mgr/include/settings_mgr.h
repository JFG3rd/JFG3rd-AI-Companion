#pragma once

/* Body display settings, persisted as one NVS blob (namespace "body").
 *
 * Follows SpectraLab-P4's settings_mgr pattern (see components/README.md),
 * much reduced: no SD card, no presets. Wi-Fi networks are NOT here; net_mgr
 * keeps those in its own namespace.
 *
 * Growing body_settings_t changes the blob size, and a blob whose size or
 * version does not match is ignored: the device then boots on defaults once.
 * That is expected, not a bug. Everything loaded or received from the web is
 * passed through settings_mgr_sanitize() first. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SETTINGS_HOST_MAX 64   /* 63 chars + NUL */

typedef struct {
    char     pi_host[SETTINGS_HOST_MAX];  /* IP or hostname; "" = not set */
    uint16_t pi_port;                     /* 1..65535 */
    uint16_t rotation;                    /* 0, 90, 180 or 270 (applied at boot) */
    uint8_t  brightness;                  /* backlight, 5..100 % */
    bool     show_status;                 /* status overlay on the body screen */
} body_settings_t;

/* Load the stored settings into *out. Falls back to *defaults (and returns
 * ESP_ERR_NOT_FOUND) when nothing valid is stored. *out is always usable. */
esp_err_t settings_mgr_load(body_settings_t *out, const body_settings_t *defaults);

/* Sanitize a copy of *in and persist it. Safe from any task. */
esp_err_t settings_mgr_save(const body_settings_t *in);

/* Privacy mode, stored under its own key so it survives restarts without
 * touching the settings blob: a restart must never quietly switch the
 * microphone and camera back on. A missing key means off (a new device). */
bool      settings_mgr_load_privacy(void);
esp_err_t settings_mgr_save_privacy(bool on);

/* Skin colour (0xRRGGBB) for the hands and neck, following the head's face
 * colour (face_style). Returns false when none is stored. */
/* Small extra values under their own keys (look, background): true when a
 * value of exactly `len` bytes is stored. */
bool      settings_mgr_load_blob(const char *key, void *buf, size_t len);
esp_err_t settings_mgr_save_blob(const char *key, const void *buf, size_t len);  /* len 0 forgets it */

bool      settings_mgr_load_skin(uint32_t *rgb);
esp_err_t settings_mgr_save_skin(bool set, uint32_t rgb);  /* set = false forgets it */

/* Clamp every field to a legal value; an invalid host becomes "". */
void settings_mgr_sanitize(body_settings_t *s);

/* Host names and IPv4 literals only: letters, digits, '.', '-'; 1..63 chars. */
bool settings_mgr_host_valid(const char *host);

#ifdef __cplusplus
}
#endif
