// The JPEG encoder's work memory in PSRAM (2026-12-07).
//
// esp_new_jpeg asks for its work buffers ("_inner": a 10 KB one and smaller ones) in internal RAM first, and
// the head opens the encoder for every live frame (~5 a second). It took ~10 KB of the head's ~30 KB internal
// RAM each time, or failed (~7 failed tries a second, the largest free block being ~7 KB), and while it held
// it the Wi-Fi could not get its 1.6 KB transmit buffers: a send failed and the link to the Pi dropped
// (10 times in 20 minutes with eye contact on). platformio.ini wraps the two functions (-Wl,--wrap=...): PSRAM
// first, internal RAM only if PSRAM is out. (The encoder's other buffers already prefer PSRAM.)
#include <esp_heap_caps.h>

#include <cstddef>

namespace {
constexpr uint32_t kPsram    = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
constexpr uint32_t kInternal = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
}  // namespace

extern "C" void* __wrap_jpeg_calloc_inner(size_t size)
{
    return heap_caps_calloc_prefer(1, size, 2, kPsram, kInternal);
}

extern "C" void* __wrap_jpeg_calloc_align_inner(size_t size, int aligned)
{
    void* p = heap_caps_aligned_calloc(static_cast<size_t>(aligned), 1, size, kPsram);
    return p ? p : heap_caps_aligned_calloc(static_cast<size_t>(aligned), 1, size, kInternal);
}
