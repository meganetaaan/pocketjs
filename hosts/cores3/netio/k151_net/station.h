#pragma once
#include <stdbool.h>
#include "quickjs.h"

void station_install(JSContext *ctx);
bool station_clock_ready(void);
