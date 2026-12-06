// CardFetcher: downloads a card the Pi drew (display_show card "image") in its own task:
// GET http://<pi>:<port><path>?w=W&h=H -> exactly W*H*2 bytes of RGB565 into PSRAM.
// The app asks with request() and collects the pixels with take(); a newer request
// makes an older download's result stale (dropped). Never touches LVGL.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "DeviceTrust.h"

class CardFetcher {
public:
    enum class Result : uint8_t { None, Ready, Failed };

    void start();
    // A new download; any earlier one is forgotten. Returns its number.
    uint32_t request(const char* host, uint16_t port, const char* path, int32_t w, int32_t h);
    // The result of download `id`: Ready hands over the pixels (the caller frees them with
    // heap_caps_free); Failed once; None while it runs (or for a stale id).
    Result take(uint32_t id, uint8_t** pixels, int32_t* w, int32_t* h);
    // M1.4: paired, the cards come over HTTPS from port + 1 (the Pi's certificate checked).
    void setCredentials(const PiCreds& creds);

private:
    struct Job {
        uint32_t id;
        char host[64];
        uint16_t port;
        char path[48];
        int32_t w, h;
    };
    static void task(void* arg);
    void run(const Job& job);

    QueueHandle_t _queue = nullptr;
    std::atomic<uint32_t> _next{0};
    std::mutex _mutex;
    uint32_t _done_id = 0;
    Result _done      = Result::None;
    uint8_t* _pixels  = nullptr;
    int32_t _w = 0, _h = 0;
    PiCreds* _creds = newPiCreds();  // PSRAM; guarded by _mutex
};
