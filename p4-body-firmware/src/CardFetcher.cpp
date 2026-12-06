#include "CardFetcher.h"

#include <cstdio>
#include <cstring>

#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"

static const char* TAG = "card";

namespace {
constexpr int kTimeoutMs       = 8000;
constexpr int32_t kMaxSide     = 1024;
constexpr uint32_t kStackBytes = 8192;  // HTTPS (M1.4)

uint32_t nowMs()
{
    return static_cast<uint32_t>(xTaskGetTickCount() * portTICK_PERIOD_MS);
}
}  // namespace

void CardFetcher::start()
{
    if (_queue) return;
    _queue = xQueueCreate(1, sizeof(Job));
    xTaskCreate(task, "card_fetch", kStackBytes, this, tskIDLE_PRIORITY + 2, nullptr);
}

uint32_t CardFetcher::request(const char* host, uint16_t port, const char* path, int32_t w, int32_t h)
{
    Job job{};
    job.id = ++_next;
    std::snprintf(job.host, sizeof(job.host), "%s", host);
    job.port = port;
    std::snprintf(job.path, sizeof(job.path), "%s", path);
    job.w = w;
    job.h = h;
    if (_queue) {
        xQueueOverwrite(_queue, &job);  // only the newest card matters
    }
    return job.id;
}

CardFetcher::Result CardFetcher::take(uint32_t id, uint8_t** pixels, int32_t* w, int32_t* h)
{
    std::lock_guard<std::mutex> lock(_mutex);
    if (_done_id != id || _done == Result::None) {
        return Result::None;
    }
    const Result r = _done;
    _done          = Result::None;
    *pixels        = _pixels;
    *w             = _w;
    *h             = _h;
    _pixels        = nullptr;
    return r;
}

void CardFetcher::setCredentials(const PiCreds& creds)
{
    std::lock_guard<std::mutex> lock(_mutex);
    *_creds = creds;
}

void CardFetcher::task(void* arg)
{
    auto* self = static_cast<CardFetcher*>(arg);
    Job job;
    for (;;) {
        if (xQueueReceive(self->_queue, &job, portMAX_DELAY) == pdTRUE) {
            self->run(job);
        }
    }
}

void CardFetcher::run(const Job& job)
{
    uint8_t* buf      = nullptr;
    bool ok           = false;
    const size_t need = static_cast<size_t>(job.w) * static_cast<size_t>(job.h) * 2;
    if (job.w > 0 && job.h > 0 && job.w <= kMaxSide && job.h <= kMaxSide && job.host[0]) {
        static PiCreds& creds = *newPiCreds();  // this task only
        {
            std::lock_guard<std::mutex> lock(_mutex);
            creds = *_creds;
        }
        const bool tls = creds.usable();
        char url[160];
        std::snprintf(url, sizeof(url), "%s://%s:%u%s?w=%ld&h=%ld", tls ? "https" : "http", job.host,
                      static_cast<unsigned>(tls ? job.port + 1 : job.port), job.path, static_cast<long>(job.w),
                      static_cast<long>(job.h));
        esp_http_client_config_t cfg = {};
        cfg.url                      = url;
        cfg.timeout_ms               = kTimeoutMs;
        if (tls) {
            cfg.cert_pem    = reinterpret_cast<const char*>(creds.ca);
            cfg.cert_len    = creds.ca_len;
            cfg.common_name = kPiCertName;
        }
        esp_http_client_handle_t c   = esp_http_client_init(&cfg);
        const uint32_t started       = nowMs();
        if (c && esp_http_client_open(c, 0) == ESP_OK) {
            const int64_t length = esp_http_client_fetch_headers(c);
            const int status     = esp_http_client_get_status_code(c);
            if (status == 200 && length == static_cast<int64_t>(need)) {
                buf         = static_cast<uint8_t*>(heap_caps_malloc(need, MALLOC_CAP_SPIRAM));
                size_t got  = 0;
                while (buf && got < need) {
                    const int n = esp_http_client_read(c, reinterpret_cast<char*>(buf) + got,
                                                       static_cast<int>(need - got));
                    if (n <= 0) break;
                    got += static_cast<size_t>(n);
                }
                ok = buf && got == need;
            } else {
                ESP_LOGW(TAG, "card %s: HTTP %d, %lld bytes (expected %u)", job.path, status,
                         static_cast<long long>(length), static_cast<unsigned>(need));
            }
        } else {
            ESP_LOGW(TAG, "card %s: no connection to the Pi", job.path);
        }
        if (c) {
            esp_http_client_cleanup(c);
        }
        if (ok) {
            ESP_LOGI(TAG, "card %ldx%ld loaded in %lu ms", static_cast<long>(job.w), static_cast<long>(job.h),
                     static_cast<unsigned long>(nowMs() - started));
        }
    }
    if (!ok && buf) {
        heap_caps_free(buf);
        buf = nullptr;
    }
    std::lock_guard<std::mutex> lock(_mutex);
    if (_pixels) {
        heap_caps_free(_pixels);  // an earlier result nobody took
        _pixels = nullptr;
    }
    if (job.id != _next.load()) {
        if (buf) heap_caps_free(buf);  // a newer card was asked for meanwhile
        return;
    }
    _done_id = job.id;
    _done    = ok ? Result::Ready : Result::Failed;
    _pixels  = buf;
    _w       = job.w;
    _h       = job.h;
}
