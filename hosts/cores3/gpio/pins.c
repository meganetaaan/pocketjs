#include "quickjs.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/uart.h"
#include <stdlib.h>
#include <stdatomic.h>

enum { DIGITAL, PWM, SERIAL };
enum { READ, WRITE, POLL, FREQUENCY };
enum { PWM_BIT = 4, UART_BIT = 8, TX_LIMIT = 128 };
#define SPEED LEDC_LOW_SPEED_MODE
#define CHANNEL LEDC_CHANNEL_0
#define TIMER LEDC_TIMER_0
#define PORT UART_NUM_2

#ifdef K151_VOICE_HIL
#include "soc/gpio_reg.h"
#include "soc/gpio_sig_map.h"
#include "soc/soc.h"
#include "soc/soc_caps.h"
#define RX_ROUTE (GPIO_FUNC0_IN_SEL_CFG_REG + U2RXD_IN_IDX * 4)
static bool routes_ok(bool attached) {
    for (unsigned pin=0; pin<SOC_GPIO_PIN_COUNT; ++pin) {
        uint32_t sig = REG_GET_FIELD(GPIO_FUNC0_OUT_SEL_CFG_REG + pin*4, GPIO_FUNC0_OUT_SEL);
        if (sig == U2RTS_OUT_IDX || sig == U2DTR_OUT_IDX ||
            (sig == U2TXD_OUT_IDX) != (attached && pin == 1)) return false;
    }
    return !attached || ((REG_READ(RX_ROUTE) & 0xff) == (GPIO_SIG0_IN_SEL | 2u) &&
        !(REG_READ(GPIO_ENABLE_REG) & 4u));
}
#endif

typedef struct {
    unsigned mask;
    int kind, pin, mode;
    bool interrupt, timer, channel, driver;
#ifdef K151_VOICE_HIL
    uint32_t saved_rx;
#endif
} lease;

static atomic_uint used;
// ISR arguments never point into a guest heap. The low bit of the
// per-pin generation records one or more pending edges.
static atomic_uint edges[2];

static void on_edge(void *arg)
{
    unsigned token = (uintptr_t)arg;
    atomic_compare_exchange_strong(&edges[(token >> 1) & 1], &token, token | 1);
}

static void release(lease *p)
{
    if (!p->mask) return;
    if (p->interrupt) {
        gpio_isr_handler_remove(p->pin);
        atomic_fetch_add(&edges[p->pin-1], 4);
    }
    if (p->channel) {
        ledc_stop(SPEED, CHANNEL, 0);
        ledc_channel_config_t cfg = {.speed_mode=SPEED, .channel=CHANNEL, .deconfigure=true};
        ledc_channel_config(&cfg);
    }
    if (p->timer) {
        ledc_timer_pause(SPEED, TIMER);
        ledc_timer_config_t cfg = {.speed_mode=SPEED, .timer_num=TIMER, .deconfigure=true};
        ledc_timer_config(&cfg);
    }
    if (p->driver) {
        uart_wait_tx_done(PORT, pdMS_TO_TICKS(150));
        uart_set_loop_back(PORT, false);
        uart_driver_delete(PORT);
#ifdef K151_VOICE_HIL
        gpio_set_direction(1, GPIO_MODE_INPUT);
        gpio_set_direction(2, GPIO_MODE_INPUT);
        if (REG_GET_FIELD(GPIO_FUNC1_OUT_SEL_CFG_REG, GPIO_FUNC1_OUT_SEL) == U2TXD_OUT_IDX)
            REG_SET_FIELD(GPIO_FUNC1_OUT_SEL_CFG_REG, GPIO_FUNC1_OUT_SEL, SIG_GPIO_OUT_IDX);
        REG_WRITE(RX_ROUTE, p->saved_rx);
#endif
    }
    for (int i = 1; i <= 2; i++)
        if (p->mask & (1u << (i-1))) gpio_reset_pin(i);
    atomic_fetch_and(&used, ~p->mask);
    p->mask = 0;
}

static void finalize(void *arg)
{
    release(arg);
    free(arg);
}

static esp_err_t digital(lease *p, int edge, int initial)
{
    bool output = p->mode >= 8;
    if (output) {
        esp_err_t err = gpio_set_level(p->pin, initial);
        if (err) return err;
    }
    gpio_config_t cfg = {
        .pin_bit_mask = 1ULL << p->pin,
        .mode = !output ? GPIO_MODE_INPUT : p->mode == 8 ? GPIO_MODE_OUTPUT : GPIO_MODE_OUTPUT_OD,
        .pull_up_en = !output && (p->mode & 1),
        .pull_down_en = !output && (p->mode & 2),
    };
    esp_err_t err = gpio_config(&cfg);
    if (err || !edge) return err;
    static atomic_bool service;
    if (!atomic_load(&service)) {
        err = gpio_install_isr_service(0);
        if (err && err != ESP_ERR_INVALID_STATE) return err;
        atomic_store(&service, true);
    }
    err = gpio_set_intr_type(p->pin, edge == 3 ? GPIO_INTR_ANYEDGE :
                              edge == 1 ? GPIO_INTR_POSEDGE : GPIO_INTR_NEGEDGE);
    if (err) return err;
    unsigned index = p->pin-1;
    unsigned token = (atomic_load(&edges[index]) & ~3u) | (index << 1);
    atomic_store(&edges[index], token);
    err = gpio_isr_handler_add(p->pin, on_edge, (void *)(uintptr_t)token);
    p->interrupt = err == ESP_OK;
    return err;
}

static esp_err_t pwm(lease *p, int hz)
{
    ledc_timer_config_t timer = {
        .speed_mode=SPEED, .timer_num=TIMER, .freq_hz=hz,
        .duty_resolution=p->mode, .clk_cfg=LEDC_AUTO_CLK,
    };
    esp_err_t err = ledc_timer_config(&timer);
    if (err) return err;
    p->timer = true;
    ledc_channel_config_t channel = {
        .gpio_num=p->pin, .speed_mode=SPEED, .channel=CHANNEL, .timer_sel=TIMER,
    };
    err = ledc_channel_config(&channel);
    p->channel = err == ESP_OK;
    return err;
}

static esp_err_t serial(lease *p, int baud)
{
    uart_config_t config = {
        .baud_rate=baud, .data_bits=UART_DATA_8_BITS, .parity=UART_PARITY_DISABLE,
        .stop_bits=UART_STOP_BITS_1, .source_clk=UART_SCLK_DEFAULT,
    };
    if (uart_is_driver_installed(PORT)) return ESP_ERR_INVALID_STATE;
#ifdef K151_VOICE_HIL
    if (!routes_ok(false)) return ESP_ERR_INVALID_STATE;
    p->saved_rx = REG_READ(RX_ROUTE);
#endif
    esp_err_t err = uart_driver_install(PORT, 2048, 0, 0, NULL, 0);
    if (err) return err;
    p->driver = true;
    err = uart_param_config(PORT, &config);
    if (err) return err;
#ifdef K151_UART_FIXTURE
    if (!p->pin) return uart_set_loop_back(PORT, true);
#endif
#ifdef K151_VOICE_HIL
    err = uart_set_loop_back(PORT, false);
    if (err) return err;
#endif
    err = uart_set_pin(PORT, p->pin, p->mode, -1, -1);
#ifdef K151_VOICE_HIL
    if (!err && !routes_ok(true)) return ESP_ERR_INVALID_STATE;
#endif
    return err;
}

static bool integer(JSContext *ctx, JSValueConst v, int *out)
{
    double n;
    if (!JS_IsNumber(v) || JS_ToFloat64(ctx, &n, v) || !(n >= 0 && n <= 2000000)) return false;
    *out = (int)n;
    return n == *out;
}

static JSValue operate(JSContext *ctx, JSValueConst self, int argc,
                       JSValueConst *argv, int magic, void *opaque)
{
    lease *p = opaque;
    if (!argc) {
        release(p);
        return JS_UNDEFINED;
    }
    if (!p->mask) return JS_ThrowSyntaxError(ctx, "closed pin");
    int op, value;
    if (!integer(ctx, argv[0], &op)) return JS_ThrowTypeError(ctx, "invalid operation");
    if (p->kind == SERIAL) {
        size_t available = 0;
        if (uart_get_buffered_data_len(PORT, &available)) return JS_ThrowPlainError(ctx, "UART status");
        if (op == POLL)
            return JS_NewInt32(ctx, available | (uart_wait_tx_done(PORT, 0) == ESP_OK ? 65536 : 0));
        if (argc == 2 && (op == READ || op == WRITE)) {
            size_t size;
            uint8_t *bytes = JS_GetArrayBuffer(ctx, &size, argv[1]);
            if (!bytes) return JS_EXCEPTION;
            if (!size) return JS_ThrowRangeError(ctx, "empty UART buffer");
            if (op == READ) {
                int count = uart_read_bytes(PORT, bytes, size < available ? size : available, 0);
                if (count < 0) return JS_ThrowPlainError(ctx, "UART read");
                return JS_NewInt32(ctx, count);
            }
            if (size > TX_LIMIT || uart_wait_tx_done(PORT, 0) != ESP_OK)
                return JS_ThrowRangeError(ctx, "UART full");
            if (uart_tx_chars(PORT, (const char *)bytes, size) != (int)size)
                return JS_ThrowPlainError(ctx, "UART short write");
            return JS_UNDEFINED;
        }
    } else if (p->kind == DIGITAL && p->mode < 8) {
        if (op == READ) return JS_NewInt32(ctx, gpio_get_level(p->pin));
        if (op == POLL) return JS_NewBool(ctx, atomic_fetch_and(&edges[p->pin-1], ~1u) & 1);
    } else if (op == FREQUENCY && p->kind == PWM) {
        return JS_NewInt32(ctx, ledc_get_freq(SPEED, TIMER));
    } else if (op == WRITE && argc == 2 && integer(ctx, argv[1], &value) &&
               value < (p->kind == PWM ? 1 << p->mode : 2)) {
        esp_err_t err = p->kind == PWM ? ledc_set_duty_and_update(SPEED, CHANNEL, value, 0)
                                       : gpio_set_level(p->pin, value);
        if (err) return JS_ThrowPlainError(ctx, "pin write: %s", esp_err_to_name(err));
        return JS_UNDEFINED;
    }
    return JS_ThrowRangeError(ctx, "unsupported pin operation");
}

#ifdef K151_VOICE_HIL
extern bool k151_pins_armed(void);
static JSValue idle(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv) {
    return JS_NewBool(ctx, !atomic_load(&used) && routes_ok(false) && !uart_is_driver_installed(PORT) &&
        !(REG_READ(GPIO_ENABLE_REG) & 6u) &&
        REG_GET_FIELD(GPIO_FUNC1_OUT_SEL_CFG_REG, GPIO_FUNC1_OUT_SEL) == SIG_GPIO_OUT_IDX &&
        REG_GET_FIELD(GPIO_FUNC2_OUT_SEL_CFG_REG, GPIO_FUNC2_OUT_SEL) == SIG_GPIO_OUT_IDX);
}
#endif
static JSValue acquire(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    int kind, pin, mode, rate, initial;
    if (argc != 5 || !integer(ctx, argv[0], &kind) || !integer(ctx, argv[1], &pin) ||
        !integer(ctx, argv[2], &mode) || !integer(ctx, argv[3], &rate) ||
        !integer(ctx, argv[4], &initial))
        return JS_ThrowTypeError(ctx, "invalid pin configuration");
#ifdef K151_VOICE_HIL
    if (!k151_pins_armed() || !((kind == SERIAL && pin == 1 && mode == 2) ||
        (kind == DIGITAL && ((pin == 1 && mode == 8) || (pin == 2 && mode == 0)))))
        return JS_ThrowRangeError(ctx,"jumper test not armed");
#endif
    bool port_a = pin == 1 || pin == 2;
    unsigned mask;
    if (kind == DIGITAL && port_a && initial <= 1 &&
        ((mode <= 3 && rate <= 3) || ((mode == 8 || mode == 9) && !rate)))
        mask = 1u << (pin-1);
    else if (kind == PWM && port_a && mode >= 1 && mode <= 14 && rate > 0)
        mask = PWM_BIT | (1u << (pin-1));
    else if (kind == SERIAL && rate >= 9600 && port_a && mode == 3-pin)
        mask = UART_BIT | 3;
#ifdef K151_UART_FIXTURE
    else if (kind == SERIAL && !pin && !mode && rate >= 9600)
        mask = UART_BIT;
#endif
    else return JS_ThrowRangeError(ctx, "K151 pin or mode unavailable");
    lease *p = calloc(1, sizeof *p);
    if (!p) return JS_ThrowOutOfMemory(ctx);
    JSValue handle = JS_NewCClosure(ctx, operate, NULL, finalize, 0, 0, p);
    if (JS_IsException(handle)) {
        free(p);
        return handle;
    }
    unsigned old = atomic_load(&used);
    do {
        if (old & mask) {
            JS_FreeValue(ctx, handle);
            return JS_ThrowRangeError(ctx, "K151 pin or peripheral busy");
        }
    } while (!atomic_compare_exchange_weak(&used, &old, old | mask));
    *p = (lease){.kind=kind, .pin=pin, .mode=mode, .mask=mask};
    esp_err_t err = kind == DIGITAL ? digital(p, rate, initial) :
                    kind == PWM ? pwm(p, rate) : serial(p, rate);
    if (err) {
        JS_FreeValue(ctx, handle);
        return JS_ThrowPlainError(ctx, "K151 open: %s", esp_err_to_name(err));
    }
    return handle;
}

void install_pins(JSContext *ctx)
{
    JSValue global = JS_GetGlobalObject(ctx);
#ifdef K151_VOICE_HIL
    JS_DefinePropertyValueStr(ctx, global, "__pinsIdle", JS_NewCFunction(ctx, idle, "idle", 0), 0);
#endif
    JS_DefinePropertyValueStr(ctx, global, "__pin", JS_NewCFunction(ctx, acquire, "__pin", 5), 0);
    JS_FreeValue(ctx, global);
}
