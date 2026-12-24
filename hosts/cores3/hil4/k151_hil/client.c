#include "k151_hil.h"
#include <stdint.h>
#include <string.h>
#ifndef HIL_HOST_TEST
#include "sdkconfig.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_timer.h"
#include "k151_net.h"
#include "hal/usb_serial_jtag_ll.h"
#if !CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG || CONFIG_POCKET_APP_PROFILE || defined(CONFIG_K151_FIXTURE)
#error "HIL requires the normal client with exclusive USB Serial/JTAG input"
#endif
#endif

// Only the PocketJS task reads the FIFO. No synthetic pointer injection.
static enum { IDLE, TRACE, ARMED, CONFIRM, VOICE_CONFIRM, STARTING, JOINING, NET_RUN, VOICE_RUN, PINS_RUN, CANCELLING } phase;
static int64_t deadline, confirm_from;
static uint32_t previous_sequence;
static bool pressed;
static int first_x, first_y, samples;
static struct {
    uint8_t ssid[32], key[63];
    size_t ssid_len, key_len;
} credentials;

static void wipe(void *p, size_t n) {
    volatile uint8_t *bytes = p;
    while (n--) *bytes++ = 0;
}

static void finish(const char *status) {
    wipe(&credentials, sizeof credentials);
    phase = IDLE;
    ESP_LOGI("hil4","HIL4 %s", status);
}

static int digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

static size_t decode(const char *hex, uint8_t *out, size_t capacity) {
    size_t length = strlen(hex);
    if (length % 2 || length > capacity * 2) return 0;
    for (size_t i = 0; i < length; i += 2) {
        int a = digit(hex[i]), b = digit(hex[i+1]);
        if (a < 0 || b < 0 || !(a || b)) return 0;
        out[i/2] = (a << 4) | b;
    }
    return length/2;
}

#ifdef K151_VOICE_HIL
static int64_t voice_from, tap_until, tap_barrier;
static bool tap_down, released;

static bool start_local(void) {
    int64_t now = esp_timer_get_time();
    if (phase != IDLE || !tap_until || now > tap_until) return false;
    tap_until = 0;
    phase = VOICE_RUN;
    voice_from = now;
    deadline = now + 10000000;
    return true;
}

// The USB parser and guest run on the same app task. An AP confirmation
// never authorizes capture. No active lease can be replaced by another.
bool k151_voice_armed(void) {
    int64_t now = esp_timer_get_time();
    return phase == VOICE_RUN && now >= voice_from && now < deadline;
}

bool k151_pins_armed(void) {
    return phase == PINS_RUN && esp_timer_get_time() < deadline;
}

static int action(void) {
    if (k151_pins_armed()) return 3;
    if (phase == NET_RUN) return 1;
    if (phase == VOICE_RUN && k151_voice_armed()) return 2;
    if (phase == CANCELLING) return -1;
    return 0;
}
#ifndef HIL_HOST_TEST
#include "quickjs.h"
static JSValue local_tap(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv) {
    return JS_NewBool(ctx,start_local());
}
static JSValue inspect(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv) {
    return JS_NewInt32(ctx, action());
}
static JSValue millis(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv) {
    return JS_NewFloat64(ctx, esp_timer_get_time()/1000.0);
}
static JSValue complete(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv) {
    if (phase >= NET_RUN) {
        tap_barrier = esp_timer_get_time();
        phase = IDLE;
    }
    return JS_UNDEFINED;
}
void k151_hil_install(void *context, JSContext *ctx) {
    JSValue g = JS_GetGlobalObject(ctx);
    JS_DefinePropertyValueStr(ctx,g,"__hilTap",JS_NewCFunction(ctx,local_tap,"tap",0),0);
    JS_DefinePropertyValueStr(ctx,g,"__hilAction",JS_NewCFunction(ctx,inspect,"action",0),0);
    JS_DefinePropertyValueStr(ctx,g,"__hilMillis",JS_NewCFunction(ctx,millis,"millis",0),0);
    JS_DefinePropertyValueStr(ctx,g,"__hilDone",JS_NewCFunction(ctx,complete,"done",0),0);
    JS_FreeValue(ctx,g);
}
#endif
#endif

static void command(char *line, int64_t now) {
    #ifdef K151_VOICE_HIL
    if (!strcmp(line, "HIL4 STOP") && phase >= NET_RUN) {
        phase = CANCELLING;
        ESP_LOGI("hil4","HIL4 STOPPED");
        return;
    }
    if (phase == ARMED && !strcmp(line, "HIL4 G1-G2 ONLY")) {
        phase = PINS_RUN;
        deadline = now + 8000000;
        ESP_LOGI("hil4","HIL4 PINS START");
        return;
    }
    if (phase == ARMED && !strcmp(line, "HIL4 NET")) {
        phase = NET_RUN;
        deadline = now + 30000000;
        ESP_LOGI("hil4","HIL4 NET START");
        return;
    }
    if (phase == ARMED && !strcmp(line, "HIL4 VOICE")) {
        phase = VOICE_CONFIRM;
        deadline = now + 20000000;
        confirm_from = esp_timer_get_time();
        ESP_LOGI("hil4","HIL4 VOICE CONFIRM");
        return;
    }
#endif
    if (!strcmp(line, "HIL4 STOP") && phase <= VOICE_CONFIRM) {
        finish("STOPPED");
    } else if (!strcmp(line, "HIL4 ARM") && phase == IDLE) {
        const uint8_t expected[6] = {CORES3_HIL_MAC};
        uint8_t mac[6];
        if (esp_efuse_mac_get_default(mac) != ESP_OK || memcmp(expected,mac,6)) {
            finish("REJECT");
            return;
        }
        phase = ARMED;
        deadline = now + 10000000;
        ESP_LOGI("hil4","HIL4 READY %02x%02x%02x%02x%02x%02x", mac[0],mac[1],mac[2],mac[3],mac[4],mac[5]);
    } else if (phase == ARMED && !strcmp(line, "HIL4 TRACE")) {
        phase = TRACE;
        deadline = now + 120000000;
        ESP_LOGI("hil4","HIL4 TRACE");
    } else if (phase == ARMED && !strncmp(line, "HIL4 AP ", 8)) {
        char *key = strchr(line + 8, ' ');
        if (!key) { finish("REJECT"); return; }
        *key++ = 0;
        credentials.ssid_len = decode(line+8, credentials.ssid, sizeof credentials.ssid);
        credentials.key_len = decode(key, credentials.key, sizeof credentials.key);
        if (!credentials.ssid_len || credentials.key_len < 8) { finish("REJECT"); return; }
        deadline = now + 20000000;
        confirm_from = esp_timer_get_time();
        phase = CONFIRM;
        ESP_LOGI("hil4","HIL4 CONFIRM");
    } else if (phase <= VOICE_CONFIRM && !strncmp(line, "HIL4 ", 5)) {
        finish("REJECT");
    }
}

static void receive(int64_t now) {
    static char line[202];
    static size_t length;
    static bool discard;
    static int64_t expires;
    if (length && now >= expires) {
        wipe(line,sizeof line);
        length = 0;
        discard = true;
    }
    for (int i = 0; i < 64; ++i) {
        uint8_t c;
        if (usb_serial_jtag_ll_read_rxfifo(&c,1) != 1) break;
        if (c == '\n') {
            if (!discard && length) command(line,now);
            wipe(line,sizeof line);
            length = 0;
            discard = false;
            continue;
        }
        if (discard) continue;
        if (length == sizeof line - 1 || c < ' ' || c > '~') {
            wipe(line,sizeof line);
            length = 0;
            discard = true;
            continue;
        }
        if (!length) expires = now + 2000000;
        line[length++] = (char)c;
    }
}

void k151_hil_poll(bool down, int x, int y, k151_raw_touch raw) {
    int64_t now = esp_timer_get_time();
    if (phase >= NET_RUN && now >= deadline) phase = CANCELLING;
    else if (phase != IDLE && now >= deadline) finish("TIMEOUT");
    receive(now);
#ifdef K151_VOICE_HIL
    // Require an idle physical down/up pair plus the renderer's onPress.
    // A contact already held at boot, during another job or after an I/O
    // cancellation (raw.up_us cleared) cannot authorize the next recording.
    if (phase != IDLE || down) tap_until = 0;
    if (phase != IDLE) tap_barrier = now;
    if (down && !pressed) {
        tap_down = released && phase == IDLE && raw.down_us > tap_barrier;
        tap_barrier = now;
    }
    if (phase != IDLE) tap_down = false;
    if (!down && pressed && tap_down && raw.up_us && raw.up_us <= now &&
        now - raw.up_us <= K151_FRESH_US && (x || y))
        tap_until = now + 120000;
    released = !down && phase == IDLE && raw.up_us != 0;
#endif
    if (down && !pressed) { first_x = x; first_y = y; samples = 0; }
    if (down && samples < 65535) ++samples;
    if (phase == TRACE && pressed && !down)
        ESP_LOGI("hil4","HIL4 TOUCH %d %d %d %d %d",first_x,first_y,x,y,samples);
    pressed = down;
    if (phase == CONFIRM || phase == VOICE_CONFIRM) {
        if (raw.sequence == previous_sequence) return;
        previous_sequence = raw.sequence;
        if (raw.up_us > confirm_from && raw.corner_since_us > raw.up_us &&
            raw.sample_us - raw.corner_since_us >= 1500000 &&
            now >= raw.sample_us && now - raw.sample_us <= K151_FRESH_US) {
#ifdef K151_VOICE_HIL
            if (phase == VOICE_CONFIRM) {
                phase = VOICE_RUN;
                voice_from = now + 1000000;
                deadline = now + 10000000;
                ESP_LOGI("hil4","HIL4 VOICE START");
                return;
            }
#endif
            if (k151_station_start() != ESP_OK) { finish("FAILED"); return; }
            phase = STARTING;
            deadline = now + 5000000;
        }
    } else if (phase == STARTING) {
        int state = k151_station_state();
        if (state == 100) return;
        if (state != 200 || k151_station_join(credentials.ssid,credentials.ssid_len,
                credentials.key,credentials.key_len) != ESP_OK) {
            finish("FAILED");
            return;
        }
        wipe(&credentials,sizeof credentials);
        phase = JOINING;
        deadline = now + 30000000;
        ESP_LOGI("hil4","HIL4 JOINING");
    } else if (phase == JOINING) {
        int state = k151_station_state();
        if (state == 500) finish("ONLINE");
        else if (state <= 200) finish("FAILED");
    }
}
