#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    int64_t sample_us, up_us, corner_since_us;
    int64_t down_us;
    bool down;
    uint32_t sequence;
} k151_raw_touch;

enum { K151_FRESH_US = 100000 };

// Under touch_lock, record the sensor cadence independently of UI replay.
static inline void k151_hil_sample(k151_raw_touch *raw, int64_t stamp,
                                  bool valid, bool down, int x, int y) {
    if (!valid || stamp <= raw->sample_us || stamp - raw->sample_us > K151_FRESH_US) {
        raw->down_us = 0;
        raw->up_us = 0;
        raw->corner_since_us = 0;
    }
    ++raw->sequence;
    raw->sample_us = stamp;
    if (!valid) return;
    if (down && !raw->down && raw->up_us) raw->down_us = stamp;
    raw->down = down;
    if (!down) raw->up_us = stamp;
    if (!down || x < 260 || x >= 320 || y < 0 || y >= 60)
        raw->corner_since_us = 0;
    else if (!raw->corner_since_us)
        raw->corner_since_us = stamp;
}

struct JSContext;
void k151_hil_install(void *context, struct JSContext *ctx);
void k151_hil_poll(bool down, int x, int y, k151_raw_touch raw);
