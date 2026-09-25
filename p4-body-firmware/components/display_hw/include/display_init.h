/* EK79007 MIPI-DSI panel + GT911 touch + LVGL port bring-up.
 * Copied from SpectraLab-P4 (Apache-2.0, commit 9cf6571); see
 * components/README.md. */
#pragma once
#include "esp_err.h"
#include "esp_lcd_panel_ops.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Initialise LCD hardware and the LVGL port; returns the lv_display_t* via
 * disp_out. rotation_deg is 0 (native 1024x600 landscape), 90, 180 or 270;
 * any other value means 0. After a 90/270 rotation LVGL reports 600x1024. */
esp_err_t display_hw_init(lv_display_t **disp_out, int rotation_deg);

/* The live DSI panel, or NULL before display_hw_init(). */
esp_lcd_panel_handle_t display_hw_get_panel(void);

#ifdef __cplusplus
}
#endif
