/* audio_io: the body's microphone and speaker (ES8311 codec over I2S, the
 * NS4150B 3 W amplifier on GPIO 53).
 *
 * Copied from SpectraLab-P4's hardware-verified components/audio_source
 * (audio_i2s.c, commit 9cf6571: ES8311 as I2S slave, MCLK = 256 x fs, analog
 * mic on the left channel, the amp enable pin) and cut down to what the
 * companion needs: 16-bit mono in and out at one sample rate. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "freertos/FreeRTOS.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Codec, I2S (full duplex) and the amplifier pin; both directions enabled. */
esp_err_t audio_io_init(uint32_t sample_rate);
bool audio_io_ready(void);

/* Play mono samples (duplicated to both I2S slots). Blocks up to `timeout`
 * while the DMA buffers are full; returns the frames written. */
size_t audio_io_play(const int16_t *mono, size_t frames, TickType_t timeout);
/* Read mono samples (the mic is the left slot). Returns the frames read. */
size_t audio_io_capture(int16_t *mono, size_t frames, TickType_t timeout);
/* Both slots: the mic (left) and the right slot, which carries what the DAC plays
 * while the echo reference is on. Either pointer may be NULL. */
size_t audio_io_capture_ref(int16_t *mic, int16_t *ref, size_t frames, TickType_t timeout);
/* The codec's echo reference (ES8311 REG44 "dac2adc", 0x58 as Espressif's
 * esp_codec_dev sets it): the DAC signal on the right ADC slot, sample-aligned
 * with the mic. Off restores the register's boot value. */
esp_err_t audio_io_set_reference(bool on);

/* Speaker volume 0..100 (codec DAC). The amplifier is switched separately so
 * an idle speaker does not hiss. */
esp_err_t audio_io_set_volume(int volume_pct);
void audio_io_amp(bool on);
/* Mic gain in dB: 0, 6, 12 ... 42. */
esp_err_t audio_io_set_mic_gain_db(int gain_db);

#ifdef __cplusplus
}
#endif
