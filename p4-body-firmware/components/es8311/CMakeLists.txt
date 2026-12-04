# espressif/es8311 1.0.0, vendored: register I/O on the shared i2c_master bus (see es8311.c).
idf_component_register(
    SRCS "es8311.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "priv_include"
    REQUIRES driver esp_driver_i2c
    PRIV_REQUIRES board_i2c esp_driver_gpio
)
