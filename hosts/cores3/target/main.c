/* SPDX-License-Identifier: MIT
 * Adapted from @pocketjs/targets 0.2.0 m5stack-stopwatch, see LICENSE.
 * The BSP initializes the panel. Only pocket_app submits pixel transfers.
 */
#include <stdbool.h>

enum { EDGE_CAPACITY = 16 };
typedef struct {
  bool down;
  int x, y;
} touch_point;

typedef struct {
  touch_point edges[EDGE_CAPACITY];
  touch_point sampled, presented;
  unsigned head, count;
  bool wait_for_up;
} touch_queue;

static void touch_cancel(touch_queue *q) {
  q->head = q->count = 0;
  // PocketJS treats lost contact as up. Let touch_next move outside
  // TapScene first, just as the USB timeout path does.
  q->sampled = (touch_point){false, 0, 0};
  if (q->presented.down) q->edges[q->count++] = q->sampled;
  q->wait_for_up = true;
}

// Return false only on overflow. Discard the ambiguous gesture, release
// the last reported contact and require a real up sample before rearming.
static bool touch_sample(touch_queue *q, bool down, int x, int y) {
  if (q->wait_for_up) {
    q->wait_for_up = down;
    return true;
  }
  bool edge = down != q->sampled.down;
  if (down) {
    q->sampled.x = x;
    q->sampled.y = y;
  }
  q->sampled.down = down;
  if (!edge) return true;
  if (q->count == EDGE_CAPACITY) {
    touch_cancel(q);
    return false;
  }
  q->edges[(q->head + q->count) % EDGE_CAPACITY] = q->sampled;
  ++q->count;
  return true;
}

static touch_point touch_next(touch_queue *q) {
  if (q->count) {
    touch_point next = q->edges[q->head];
    if (!next.down && q->presented.down &&
        (next.x != q->presented.x || next.y != q->presented.y)) {
      q->presented = (touch_point){true, next.x, next.y};
      return q->presented;
    }
    q->presented = next;
    q->head = (q->head + 1) % EDGE_CAPACITY;
    --q->count;
  } else {
    q->presented = q->sampled;
  }
  return q->presented;
}

#ifndef K151_TOUCH_TEST
#include "sdkconfig.h"
#ifdef CONFIG_K151_FIXTURE
#define K151_TEST 1
#endif
#include "cores3.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "pocket_app/app.h"
#include "pocket_modules_gen.h"
#if !defined(K151_TEST) && __has_include("k151_hil.h")
#include "k151_hil.h"
#define K151_HIL_INPUT
static k151_raw_touch raw_touch;
#endif

#define TRANSFER_ROWS 32
#define TAG "k151"

#if defined(K151_TEST) && K151_TEST
#if !CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG || CONFIG_POCKET_APP_PROFILE
#error "USB test requires exclusive access to the USB Serial/JTAG console"
#endif
#include "hal/usb_serial_jtag_ll.h"
#include <string.h>

// Test builds keep the physical I2C sampler running for bus contention,
// but isolate the UI from physical contacts during deterministic replay.
static int test_coordinate(const char **cursor, int limit) {
  const char *start = *cursor;
  int value = 0;
  while (**cursor >= '0' && **cursor <= '9') {
    if (*cursor - start == 3) return -1;
    value = value * 10 + (**cursor - '0');
    ++*cursor;
  }
  return *cursor != start && value < limit ? value : -1;
}

static bool test_command(touch_point *point, const char *line) {
  if (strcmp(line, "K151 U") == 0 && point->down) {
    point->down = false;
    return true;
  }
  if (strncmp(line, point->down ? "K151 M " : "K151 D ", 7)) return false;
  const char *cursor = line + 7;
  int x = test_coordinate(&cursor, 320);
  if (x < 0 || *cursor != ' ') return false;
  ++cursor;
  int y = test_coordinate(&cursor, 240);
  if (y < 0 || *cursor) return false;
  *point = (touch_point){true, x, y};
  return true;
}

// Consume at most one command per UI poll. A burst cannot coalesce a
// down/up pair. Drop an entire invalid line, including any command suffix.
static touch_point test_poll(void) {
  static touch_point point;
  static char line[16];
  static size_t length;
  static bool discard, releasing;
  static int64_t deadline, fragment_deadline;
  const int64_t now = esp_timer_get_time();
  if (releasing) {
    point.down = releasing = false;
    ESP_LOGI(TAG, "usb timeout U");
    return point;
  }
  if (point.down && now >= deadline) {
    // Move outside TapScene first. PocketJS treats loss of a contact as up.
    point.x = point.y = 0;
    releasing = true;
    ESP_LOGI(TAG, "usb timeout M 0 0");
    return point;
  }
  if (length && now >= fragment_deadline) discard = true;
  for (int i = 0; i < 32; ++i) {
    char c;
    if (usb_serial_jtag_ll_read_rxfifo((uint8_t *)&c, 1) != 1) break;
    if (c == '\n') {
      line[length] = 0;
      if (!discard && test_command(&point, line)) {
        deadline = now + 750000;
        ESP_LOGI(TAG, "usb %c %d %d", line[5], point.x, point.y);
      } else {
        ESP_LOGW(TAG, "usb reject");
      }
      length = 0;
      discard = false;
      break;
    }
    if (length >= sizeof(line) - 1 || c < ' ' || c > '~') discard = true;
    if (!discard) {
      line[length++] = c;
      fragment_deadline = now + 750000;
    }
  }
  return point;
}
#endif

static portMUX_TYPE touch_lock = portMUX_INITIALIZER_UNLOCKED;
static touch_queue touches;

static void touch_task(void *arg) {
  (void)arg;
  bool failed = false;
  for (;;) {
    int x = 0, y = 0;
    bool down = false;
#ifdef K151_HIL_INPUT
    int64_t stamp = esp_timer_get_time();
#endif
    esp_err_t err = cores3_touch(&down, &x, &y);
    portENTER_CRITICAL(&touch_lock);
    bool pressed = down && !touches.sampled.down && !touches.wait_for_up;
    bool overflow = false;
    if (err == ESP_OK)
      overflow = !touch_sample(&touches, down, x, y);
    else
      touch_cancel(&touches);
#ifdef K151_HIL_INPUT
    k151_hil_sample(&raw_touch, stamp, err == ESP_OK && !overflow, down, x, y);
#endif
    portEXIT_CRITICAL(&touch_lock);
    if (err != ESP_OK) {
      if (!failed) ESP_LOGW(TAG, "touch unavailable: %s", esp_err_to_name(err));
    } else if (overflow) {
      ESP_LOGW(TAG, "touch queue overflow, releasing");
    } else if (pressed) {
      ESP_LOGI(TAG, "touch x=%d y=%d", x, y);
    }
    failed = err != ESP_OK;
    vTaskDelay(pdMS_TO_TICKS(12));
  }
}

static bool touch(void *ctx, float *x, float *y) {
  (void)ctx;
  portENTER_CRITICAL(&touch_lock);
  touch_point point = touch_next(&touches);
#ifdef K151_HIL_INPUT
  k151_raw_touch raw = raw_touch;
#endif
  portEXIT_CRITICAL(&touch_lock);
#if defined(K151_TEST) && K151_TEST
  point = test_poll();
#elif defined(K151_HIL_INPUT)
  k151_hil_poll(point.down, point.x, point.y, raw);
#endif
  *x = point.x;
  *y = point.y;
  return point.down;
}

#if __has_include("k151_audio.h") || __has_include("k151_net.h")
#define K151_EVENTS
#if __has_include("k151_audio.h")
#include "k151_audio.h"
#endif
#if __has_include("k151_net.h")
#include "k151_net.h"
#endif
// The app task owns both the guest and the display. One callback group
// per turn, alternating the first opportunity after an overrun.
static int64_t deadline;
static unsigned peak_io[2], turns[2], over_budget;
// One extra readiness group per boundary. Never interrupt running JS or
// change the round-robin cursor: network retains its next scheduled turn.
static unsigned boundary;
static void drain_audio(void *ctx) {
#if __has_include("k151_audio.h")
    if (!k151_audio_wait(0)) return;
    int64_t start = esp_timer_get_time();
    k151_audio_dispatch(ctx);
    unsigned elapsed = esp_timer_get_time() - start;
    if (elapsed > peak_io[0]) peak_io[0] = elapsed;
    if (elapsed > 2000) ++over_budget;
    ++boundary;
#endif
}
static uint32_t service_io(void *ctx) {
    static unsigned next;
    const int64_t period = 1000000 / 30;
    deadline += period;
    bool served = false;
    for (;;) {
        int64_t start = esp_timer_get_time();
        if (served && start >= deadline) {
            uint32_t slots = 1 + (start - deadline) / period;
            deadline += (slots - 1) * period;
            return slots;
        }
        served = true;
        unsigned source = next++ % 2;
        if (!source) {
#if __has_include("k151_audio.h")
            k151_audio_dispatch(ctx);
#endif
        } else {
#if __has_include("k151_net.h")
            k151_net_dispatch(ctx);
#endif
        }
        unsigned elapsed = esp_timer_get_time() - start;
        if (elapsed > peak_io[source]) peak_io[source] = elapsed;
        ++turns[source];
        if (elapsed > 2000) ++over_budget;
        if (source || elapsed >= 2000) {
            int64_t remaining = deadline - esp_timer_get_time();
            if (remaining <= 0) continue;
            unsigned ticks = remaining > 4000 ? 4 : (remaining + 999) / 1000;
#if __has_include("k151_audio.h")
            k151_audio_wait(ticks);
#else
            vTaskDelay(ticks);
#endif
        }
    }
}
#endif

static int64_t tick_start, frame_start, frame_peak, gap_peak;
static void before_frame(void *ctx) {
  int64_t now = esp_timer_get_time();
  if (frame_start && now - frame_start > gap_peak) gap_peak = now - frame_start;
  frame_start = now;
#ifdef K151_EVENTS
  if (!deadline) deadline = now;
  drain_audio(ctx);
#endif
  pocket_modules_before_frame(ctx);
  tick_start = esp_timer_get_time();
}

static void after_frame(void *ctx, int32_t status) {
  static int64_t start, total, peak;
  static unsigned ticks, errors;
  int64_t now = esp_timer_get_time();
  int64_t us = now - tick_start;
  pocket_modules_after_frame(ctx, status);
#ifdef K151_EVENTS
  drain_audio(ctx);
#endif
  int64_t frame = esp_timer_get_time() - frame_start;
  if (frame > frame_peak) frame_peak = frame;
  if (!ticks) start = tick_start;
  ++ticks;
  if (status != 0) ++errors;
  total += us;
  if (us > peak) peak = us;
  if (now - start >= 5000000) {
    const unsigned mem = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    ESP_LOGI(TAG, "ticks=%u errors=%u window_us=%u mean_us=%u max_us=%u "
                  "internal=%u min=%u largest=%u dma_free=%u psram_free=%u "
                  "dma_min=%u psram_min=%u frame_max_us=%u gap_max_us=%u",
             ticks, errors, (unsigned)(now - start), (unsigned)(total / ticks),
             (unsigned)peak, (unsigned)heap_caps_get_free_size(mem),
             (unsigned)heap_caps_get_minimum_free_size(mem),
             (unsigned)heap_caps_get_largest_free_block(mem),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM),
             (unsigned)frame_peak, (unsigned)gap_peak);
    #ifdef K151_EVENTS
    ESP_LOGI(TAG,"audio_us=%u net_us=%u audio_turns=%u net_turns=%u over_2ms=%u boundary=%u",
             peak_io[0],peak_io[1],turns[0],turns[1],over_budget,boundary);
    boundary = 0;
    peak_io[0] = peak_io[1] = turns[0] = turns[1] = over_budget = 0;
#endif
    frame_peak = gap_peak = 0;
    ticks = errors = 0;
    total = peak = 0;
  }
}

void app_main(void) {
  ESP_ERROR_CHECK(cores3_init());
  pocket_modules_init();
  pocket_app_config config;
  pocket_app_config_defaults(&config);
  config.display.kind = POCKET_APP_DISPLAY_ESP_LCD;
  config.display.lcd = (pocket_display_esp_lcd_config){
      .panel = cores3_panel(),
      .io = cores3_io(),
      .width = 320,
      .height = 240,
      .strip_rows = 240,
      .buffer_count = 2,
      .frame_buffer_budget =
          2 * 320 * 240 * 2,
      .byte_swap = true,
      .transfer_rows = TRANSFER_ROWS,
      .buffer_caps = MALLOC_CAP_SPIRAM,
      .presenter_core = 0,
      .column_alignment = 2,
  };
  if (pocket_modules_has_buttons())
    config.input.buttons = pocket_modules_buttons;
  config.input.touch = touch;
  config.before_frame = before_frame;
#ifdef K151_EVENTS
  config.wait_refresh = service_io;
#endif
  config.after_frame = after_frame;
  config.on_request = pocket_modules_on_request;
  if (pocket_modules_has_on_guest_ready())
    config.on_guest_ready = pocket_modules_on_guest_ready;
  if (pocket_modules_has_before_present())
    config.before_present = pocket_modules_before_present;
#if CONFIG_POCKET_APP_MODE_AOT
  config.heap_limit = 4 * 1024 * 1024;
  config.task_stack_bytes = 256 * 1024;
  config.task_stack_caps = MALLOC_CAP_SPIRAM;
#else
  config.heap_limit = 6 * 1024 * 1024;
  config.js_heap_limit = 4 * 1024 * 1024;
  config.js_prefer_psram = true;
  config.js_texture_budget = 1024 * 1024;
  config.js_gc_growth = 512 * 1024;
  config.js_stack_limit = 320 * 1024;
  config.task_stack_bytes = 384 * 1024;
  config.task_stack_caps = MALLOC_CAP_SPIRAM;
#endif
  config.task_core = 1;

#if defined(K151_TEST) && K151_TEST

  ESP_LOGI(TAG, "usb replay enabled");
#endif
  ESP_ERROR_CHECK(xTaskCreatePinnedToCore(touch_task, "touch", 4096, NULL, 4,
                                          NULL, 0) == pdPASS
                      ? ESP_OK
                      : ESP_ERR_NO_MEM);
  pocket_app *app = NULL;
  ESP_ERROR_CHECK(pocket_app_start(&config, &app));
  pocket_modules_on_app_start(app);
  ESP_LOGI(TAG, "running, free internal=%u psram=%u",
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}


#endif
