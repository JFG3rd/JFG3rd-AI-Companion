/* Body settings persistence — see settings_mgr.h. */

#include <string.h>
#include <ctype.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "nvs.h"
#include "settings_mgr.h"

static const char *TAG = "settings";

#define NVS_NS        "body"
#define NVS_KEY       "cfg"
#define NVS_KEY_PRIV  "privacy"
#define NVS_KEY_SKIN  "skin"
#define BLOB_VERSION  1

typedef struct {
    uint16_t        version;
    uint16_t        size;   /* sizeof(body_settings_t) when written */
    body_settings_t s;
} settings_blob_t;

static SemaphoreHandle_t s_lock;

static void lock(void)
{
    /* Lazily created; the first call happens from app_main before any other
     * task can race it. */
    if (!s_lock) s_lock = xSemaphoreCreateMutex();
    xSemaphoreTake(s_lock, portMAX_DELAY);
}

static void unlock(void) { xSemaphoreGive(s_lock); }

bool settings_mgr_host_valid(const char *host)
{
    if (!host) return false;
    size_t n = strnlen(host, SETTINGS_HOST_MAX);
    if (n == 0 || n >= SETTINGS_HOST_MAX) return false;
    for (size_t i = 0; i < n; i++) {
        const unsigned char c = (unsigned char)host[i];
        if (!(isalnum(c) || c == '.' || c == '-')) return false;
    }
    return host[0] != '.' && host[0] != '-';
}

void settings_mgr_sanitize(body_settings_t *s)
{
    s->pi_host[SETTINGS_HOST_MAX - 1] = '\0';
    if (s->pi_host[0] && !settings_mgr_host_valid(s->pi_host)) {
        ESP_LOGW(TAG, "invalid Pi host dropped");
        s->pi_host[0] = '\0';
    }
    if (s->pi_port == 0) s->pi_port = 8765;
    if (s->rotation != 0 && s->rotation != 90 && s->rotation != 180 && s->rotation != 270)
        s->rotation = 0;
    if (s->brightness < 5)   s->brightness = 5;
    if (s->brightness > 100) s->brightness = 100;
    s->show_status = s->show_status ? true : false;
}

esp_err_t settings_mgr_load(body_settings_t *out, const body_settings_t *defaults)
{
    *out = *defaults;
    settings_mgr_sanitize(out);

    lock();
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READONLY, &h);
    if (err == ESP_OK) {
        settings_blob_t blob;
        size_t len = sizeof(blob);
        err = nvs_get_blob(h, NVS_KEY, &blob, &len);
        nvs_close(h);
        if (err == ESP_OK && (len != sizeof(blob) || blob.version != BLOB_VERSION ||
                              blob.size != sizeof(body_settings_t))) {
            ESP_LOGW(TAG, "stored settings have another layout; using defaults");
            err = ESP_ERR_NOT_FOUND;
        }
        if (err == ESP_OK) {
            *out = blob.s;
            settings_mgr_sanitize(out);
        }
    }
    unlock();

    if (err != ESP_OK) {
        ESP_LOGI(TAG, "no stored settings; using defaults");
        return ESP_ERR_NOT_FOUND;
    }
    ESP_LOGI(TAG, "loaded: pi=%s:%u rotation=%u brightness=%u%% status=%d",
             out->pi_host[0] ? out->pi_host : "(unset)", out->pi_port, out->rotation,
             out->brightness, out->show_status);
    return ESP_OK;
}

esp_err_t settings_mgr_save(const body_settings_t *in)
{
    settings_blob_t blob = { .version = BLOB_VERSION, .size = sizeof(body_settings_t) };
    blob.s = *in;
    settings_mgr_sanitize(&blob.s);

    lock();
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err == ESP_OK) {
        err = nvs_set_blob(h, NVS_KEY, &blob, sizeof(blob));
        if (err == ESP_OK) err = nvs_commit(h);
        nvs_close(h);
    }
    unlock();

    if (err != ESP_OK) ESP_LOGE(TAG, "save failed: %s", esp_err_to_name(err));
    return err;
}

bool settings_mgr_load_privacy(void)
{
    uint8_t on = 0;
    lock();
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u8(h, NVS_KEY_PRIV, &on);
        nvs_close(h);
    }
    unlock();
    return on != 0;
}

esp_err_t settings_mgr_save_privacy(bool on)
{
    lock();
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err == ESP_OK) {
        err = nvs_set_u8(h, NVS_KEY_PRIV, on ? 1 : 0);
        if (err == ESP_OK) err = nvs_commit(h);
        nvs_close(h);
    }
    unlock();
    if (err != ESP_OK) ESP_LOGE(TAG, "privacy save failed: %s", esp_err_to_name(err));
    return err;
}

bool settings_mgr_load_skin(uint32_t *rgb)
{
    bool found = false;
    lock();
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        found = nvs_get_u32(h, NVS_KEY_SKIN, rgb) == ESP_OK;
        nvs_close(h);
    }
    unlock();
    return found;
}

esp_err_t settings_mgr_save_skin(bool set, uint32_t rgb)
{
    lock();
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err == ESP_OK) {
        err = set ? nvs_set_u32(h, NVS_KEY_SKIN, rgb) : nvs_erase_key(h, NVS_KEY_SKIN);
        if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;  /* forgetting nothing is fine */
        if (err == ESP_OK) err = nvs_commit(h);
        nvs_close(h);
    }
    unlock();
    return err;
}

bool settings_mgr_load_blob(const char *key, void *buf, size_t len)
{
    bool ok = false;
    lock();
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        size_t n = len;
        ok = nvs_get_blob(h, key, buf, &n) == ESP_OK && n == len;
        nvs_close(h);
    }
    unlock();
    return ok;
}

esp_err_t settings_mgr_save_blob(const char *key, const void *buf, size_t len)
{
    lock();
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err == ESP_OK) {
        err = len ? nvs_set_blob(h, key, buf, len) : nvs_erase_key(h, key);
        if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
        if (err == ESP_OK) err = nvs_commit(h);
        nvs_close(h);
    }
    unlock();
    return err;
}
