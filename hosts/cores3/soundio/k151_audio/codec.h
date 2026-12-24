#pragma once
#include <stdbool.h>
#include "esp_err.h"

esp_err_t codec_open(bool loopback);
esp_err_t codec_input(bool capture);
esp_err_t codec_output(bool audible);
esp_err_t codec_close(void);
