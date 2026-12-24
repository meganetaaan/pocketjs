#pragma once
#include <stdbool.h>
#include "driver/i2c_master.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"

#ifdef __cplusplus
extern "C" {
#endif

// Single owner. Drain transfers and detach borrowed bus clients before deinit.
esp_err_t cores3_init(void);
esp_err_t cores3_deinit(void);
esp_lcd_panel_handle_t cores3_panel(void);
esp_lcd_panel_io_handle_t cores3_io(void);
i2c_master_bus_handle_t cores3_bus(void);
esp_err_t cores3_speaker_enable(bool high);
esp_err_t cores3_touch(bool *pressed, int *x, int *y);

#ifdef __cplusplus
}
#endif
