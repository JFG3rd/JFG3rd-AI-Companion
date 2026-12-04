#include "board_i2c.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "sdkconfig.h"

static const char *TAG = "board_i2c";

#define BOARD_I2C_SCL 8
#define BOARD_I2C_SDA 7

static i2c_master_bus_handle_t s_bus;

i2c_master_bus_handle_t board_i2c_bus(void)
{
    static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
    static SemaphoreHandle_t once;
    taskENTER_CRITICAL(&lock);
    if (!once) once = xSemaphoreCreateMutex();
    taskEXIT_CRITICAL(&lock);
    if (!once) return NULL;
    xSemaphoreTake(once, portMAX_DELAY);
    if (!s_bus) {
        const i2c_master_bus_config_t cfg = {
            .i2c_port          = CONFIG_BSP_I2C_NUM,
            .sda_io_num        = BOARD_I2C_SDA,
            .scl_io_num        = BOARD_I2C_SCL,
            .clk_source        = I2C_CLK_SRC_DEFAULT,
            .glitch_ignore_cnt = 7,
            .flags             = { .enable_internal_pullup = false },  /* the board has pull-ups */
        };
        esp_err_t err = i2c_new_master_bus(&cfg, &s_bus);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "bus on GPIO %d/%d: %s", BOARD_I2C_SCL, BOARD_I2C_SDA, esp_err_to_name(err));
            s_bus = NULL;
        } else {
            ESP_LOGI(TAG, "shared bus up (port %d, GPIO %d/%d): touch, codec, camera", CONFIG_BSP_I2C_NUM,
                     BOARD_I2C_SCL, BOARD_I2C_SDA);
        }
    }
    xSemaphoreGive(once);
    return s_bus;
}

esp_err_t board_i2c_add_device(uint16_t addr, uint32_t speed_hz, i2c_master_dev_handle_t *out)
{
    i2c_master_bus_handle_t bus = board_i2c_bus();
    if (!bus) return ESP_ERR_INVALID_STATE;
    const i2c_device_config_t dev = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address  = addr,
        .scl_speed_hz    = speed_hz,
    };
    return i2c_master_bus_add_device(bus, &dev, out);
}
