/* board_i2c: the board's one I2C bus (GPIO 8 SCL, 7 SDA) on the new i2c_master driver.
 *
 * The GT911 touch, the ES8311 codec and the camera's SCCB share these pads. They all go through
 * this one bus handle, so the camera can stay open without taking the pads from touch and audio
 * (SpectraLab-P4 had a legacy bus for touch/codec and esp_video's own on the same pads: starting
 * the camera killed touch and audio until the pads were reclaimed). */
#pragma once

#include "driver/i2c_master.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The bus, created on the first call (thread-safe); NULL if it could not be created. */
i2c_master_bus_handle_t board_i2c_bus(void);

/* A device on the bus at `addr` (7-bit) and `speed_hz`. */
esp_err_t board_i2c_add_device(uint16_t addr, uint32_t speed_hz, i2c_master_dev_handle_t *out);

#ifdef __cplusplus
}
#endif
