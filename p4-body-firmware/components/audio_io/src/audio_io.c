#include "audio_io.h"

#include <string.h>

#include "bsp/esp32_p4_function_ev_board.h"
#include "driver/gpio.h"
#include "driver/i2c.h"
#include "driver/i2s_std.h"
#include "es8311.h"
#include "esp_check.h"
#include "esp_log.h"

static const char *TAG = "audio_io";

/* Board wiring (ESP32-P4 Function EV Board; SpectraLab's Kconfig defaults). */
#define AUDIO_MCLK_GPIO  13
#define AUDIO_BCLK_GPIO  12
#define AUDIO_WS_GPIO    10
#define AUDIO_DOUT_GPIO  9
#define AUDIO_DIN_GPIO   11
#define AUDIO_AMP_GPIO   53   /* NS4150B enable: low = silent, whatever the codec does */
#define ES8311_I2C_ADDR  0x18
#define CHUNK_FRAMES     160  /* 10 ms at 16 kHz per I2S call */
#define ES8311_REG44     0x44 /* GPIO / dac2adc: what the ADC slots carry */
#define ES8311_REG44_REF 0x58 /* ADC on the left slot, the DAC (the reference) on the right */

static es8311_handle_t s_codec;
static i2s_chan_handle_t s_tx, s_rx;
static bool s_ready;
static int s_reg44_boot = -1;  /* REG44 as the codec came up (restored when the reference goes off) */

esp_err_t audio_io_init(uint32_t rate)
{
    if (s_ready) return ESP_OK;
    esp_err_t err = bsp_i2c_init();  /* the touch controller usually did it already */
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;

    /* The codec is the I2S slave: it runs on our MCLK/BCLK/LRCK. */
    s_codec = es8311_create(BSP_I2C_NUM, ES8311_I2C_ADDR);
    ESP_RETURN_ON_FALSE(s_codec, ESP_ERR_NO_MEM, TAG, "es8311_create failed");
    const es8311_clock_config_t clk = {
        .mclk_inverted      = false,
        .sclk_inverted      = false,
        .mclk_from_mclk_pin = true,
        .mclk_frequency     = (int)(rate * 256),
        .sample_frequency   = (int)rate,
    };
    ESP_RETURN_ON_ERROR(es8311_init(s_codec, &clk, ES8311_RESOLUTION_16, ES8311_RESOLUTION_16), TAG,
                        "es8311_init failed");
    ESP_RETURN_ON_ERROR(es8311_microphone_config(s_codec, false), TAG, "mic config failed");  /* analog mic */
    /* 30 dB: at 24 dB a voice 60-70 cm away peaked at -21 dBFS (35 dB above the room); +6 dB gives
     * speech detection more margin and still leaves ~15 dB of headroom (2026-12-01). */
    ESP_RETURN_ON_ERROR(es8311_microphone_gain_set(s_codec, ES8311_MIC_GAIN_30DB), TAG, "mic gain failed");
    ESP_RETURN_ON_ERROR(es8311_voice_volume_set(s_codec, 70, NULL), TAG, "volume failed");
    ESP_RETURN_ON_ERROR(es8311_voice_mute(s_codec, false), TAG, "unmute failed");

    const gpio_config_t amp = {.pin_bit_mask = 1ULL << AUDIO_AMP_GPIO, .mode = GPIO_MODE_OUTPUT};
    gpio_config(&amp);
    gpio_set_level(AUDIO_AMP_GPIO, 0);  /* off until something plays */

    /* One controller, both directions: they share the clocks. auto_clear: the
     * TX DMA plays silence, not its last buffer again, when nothing is written. */
    i2s_chan_config_t chan = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);
    chan.auto_clear_after_cb = true;
    ESP_RETURN_ON_ERROR(i2s_new_channel(&chan, &s_tx, &s_rx), TAG, "i2s_new_channel failed");
    i2s_std_config_t std = {
        .clk_cfg  = I2S_STD_CLK_DEFAULT_CONFIG(rate),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = AUDIO_MCLK_GPIO,
            .bclk = AUDIO_BCLK_GPIO,
            .ws   = AUDIO_WS_GPIO,
            .dout = AUDIO_DOUT_GPIO,
            .din  = AUDIO_DIN_GPIO,
        },
    };
    std.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_256;
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(s_rx, &std), TAG, "rx init failed");
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(s_tx, &std), TAG, "tx init failed");
    ESP_RETURN_ON_ERROR(i2s_channel_enable(s_tx), TAG, "tx enable failed");
    ESP_RETURN_ON_ERROR(i2s_channel_enable(s_rx), TAG, "rx enable failed");
    s_ready = true;
    ESP_LOGI(TAG, "ready: %lu Hz, 16-bit mono in and out", (unsigned long)rate);
    return ESP_OK;
}

bool audio_io_ready(void) { return s_ready; }

size_t audio_io_play(const int16_t *mono, size_t frames, TickType_t timeout)
{
    if (!s_ready) return 0;
    int16_t stereo[CHUNK_FRAMES * 2];
    size_t done = 0;
    while (done < frames) {
        const size_t n = frames - done > CHUNK_FRAMES ? CHUNK_FRAMES : frames - done;
        for (size_t i = 0; i < n; ++i) stereo[2 * i] = stereo[2 * i + 1] = mono[done + i];
        size_t written = 0;
        if (i2s_channel_write(s_tx, stereo, n * 2 * sizeof(int16_t), &written, timeout) != ESP_OK) break;
        done += written / (2 * sizeof(int16_t));
        if (written < n * 2 * sizeof(int16_t)) break;
    }
    return done;
}

size_t audio_io_capture_ref(int16_t *mic, int16_t *ref, size_t frames, TickType_t timeout)
{
    if (!s_ready) return 0;
    int16_t stereo[CHUNK_FRAMES * 2];
    size_t done = 0;
    while (done < frames) {
        const size_t n = frames - done > CHUNK_FRAMES ? CHUNK_FRAMES : frames - done;
        size_t got = 0;
        if (i2s_channel_read(s_rx, stereo, n * 2 * sizeof(int16_t), &got, timeout) != ESP_OK) break;
        const size_t f = got / (2 * sizeof(int16_t));
        for (size_t i = 0; i < f; ++i) {
            if (mic) mic[done + i] = stereo[2 * i];      /* the mic is the left slot */
            if (ref) ref[done + i] = stereo[2 * i + 1];  /* the DAC, while the reference is on */
        }
        done += f;
        if (f < n) break;
    }
    return done;
}

size_t audio_io_capture(int16_t *mono, size_t frames, TickType_t timeout)
{
    return audio_io_capture_ref(mono, NULL, frames, timeout);
}

esp_err_t audio_io_set_reference(bool on)
{
    ESP_RETURN_ON_FALSE(s_codec, ESP_ERR_INVALID_STATE, TAG, "not initialized");
    if (s_reg44_boot < 0) {
        uint8_t reg = ES8311_REG44, val = 0;
        ESP_RETURN_ON_ERROR(i2c_master_write_read_device(BSP_I2C_NUM, ES8311_I2C_ADDR, &reg, 1, &val, 1,
                                                         pdMS_TO_TICKS(50)),
                            TAG, "REG44 read failed");
        s_reg44_boot = val;
        ESP_LOGI(TAG, "REG44 at boot: 0x%02x", val);
    }
    const uint8_t cmd[2] = {ES8311_REG44, on ? ES8311_REG44_REF : (uint8_t)s_reg44_boot};
    ESP_RETURN_ON_ERROR(i2c_master_write_to_device(BSP_I2C_NUM, ES8311_I2C_ADDR, cmd, 2, pdMS_TO_TICKS(50)),
                        TAG, "REG44 write failed");
    ESP_LOGI(TAG, "echo reference %s (REG44 0x%02x)", on ? "on" : "off", cmd[1]);
    return ESP_OK;
}

esp_err_t audio_io_set_volume(int pct)
{
    ESP_RETURN_ON_FALSE(s_codec, ESP_ERR_INVALID_STATE, TAG, "not initialized");
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    return es8311_voice_volume_set(s_codec, pct, NULL);
}

void audio_io_amp(bool on)
{
    if (s_ready) gpio_set_level(AUDIO_AMP_GPIO, on ? 1 : 0);
}

esp_err_t audio_io_set_mic_gain_db(int db)
{
    ESP_RETURN_ON_FALSE(s_codec, ESP_ERR_INVALID_STATE, TAG, "not initialized");
    static const es8311_mic_gain_t steps[] = {ES8311_MIC_GAIN_0DB,  ES8311_MIC_GAIN_6DB,  ES8311_MIC_GAIN_12DB,
                                              ES8311_MIC_GAIN_18DB, ES8311_MIC_GAIN_24DB, ES8311_MIC_GAIN_30DB,
                                              ES8311_MIC_GAIN_36DB, ES8311_MIC_GAIN_42DB};
    int i = db / 6;
    if (i < 0) i = 0;
    if (i > 7) i = 7;
    return es8311_microphone_gain_set(s_codec, steps[i]);
}
