// Host-only UART driver double. No pin or serial port operations.
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#define AOT5_UART_TEST
#define ESP_LOGI(tag, fmt, ...) do { if (0) printf(fmt, __VA_ARGS__); } while (0)
#define ESP_LOGE ESP_LOGI
#define pdMS_TO_TICKS(ms) (ms)
#define REG_GET_FIELD(addr, field) matrix[(addr)/4]
enum { UART_NUM_2 = 2, UART_DATA_8_BITS, UART_PARITY_DISABLE, UART_STOP_BITS_1,
       UART_HW_FLOWCTRL_DISABLE, UART_SCLK_DEFAULT, SOC_GPIO_PIN_COUNT = 49,
       GPIO_FUNC0_OUT_SEL_CFG_REG = 0, U2TXD_OUT_IDX = 18, U2RTS_OUT_IDX, U2DTR_OUT_IDX };
enum { ESP_OK, BUSY, INSTALL, CONFIG, ENABLE, ROUTED, FLUSH, WRITE, TIMEOUT,
       READ, MISMATCH, DISABLE, REMOVE };
typedef int uart_port_t, esp_err_t, TickType_t;
typedef struct { int baud_rate, data_bits, parity, stop_bits, flow_ctrl, source_clk; } uart_config_t;
static unsigned matrix[SOC_GPIO_PIN_COUNT];
static int fail, installs, writes, deletes, disables;
static bool loop;
static uint8_t tx;
static bool uart_is_driver_installed(int p) { assert(p == UART_NUM_2); return fail == BUSY; }
static int uart_driver_install(int p, int rx, int tx_size, int n, void *q, int flags) {
    assert(p == UART_NUM_2 && rx > 128 && !tx_size && !n && !q && !flags);
    installs++;
    return fail == INSTALL;
}
static int uart_param_config(int p, const uart_config_t *c) {
    assert(p == UART_NUM_2 && c->baud_rate == 115200 && c->flow_ctrl == UART_HW_FLOWCTRL_DISABLE);
    return fail == CONFIG;
}
static int uart_set_loop_back(int p, bool enabled) {
    assert(p == UART_NUM_2);
    if (enabled && fail == ENABLE) return -1;
    if (!enabled) ++disables;
    if (enabled && fail == ROUTED) matrix[48] = U2TXD_OUT_IDX;
    loop = enabled;
    return !enabled && fail == DISABLE;
}
static int uart_flush_input(int p) { assert(loop && p == UART_NUM_2); return fail == FLUSH; }
static int uart_tx_chars(int p, const char *data, int n) {
    assert(loop && p == UART_NUM_2 && n == 1 && matrix[48] != U2TXD_OUT_IDX);
    ++writes;
    tx = (uint8_t)*data;
    return fail == WRITE ? 0 : 1;
}
static int uart_wait_tx_done(int p, int ticks) {
    assert(loop && p == UART_NUM_2 && ticks == 31);
    return fail == TIMEOUT;
}
static int uart_read_bytes(int p, uint8_t *rx, int n, int ticks) {
    assert(loop && p == UART_NUM_2 && n == 1 && ticks == 31 && fail != TIMEOUT);
    *rx = tx ^ (fail == MISMATCH);
    return fail == READ ? 0 : 1;
}
static int uart_driver_delete(int p) {
    assert(p == UART_NUM_2 && !loop);
    deletes++;
    return fail == REMOVE;
}
#include "uart.c"

int main(void) {
    assert(pocket_uart2_loopback(-1) == -1 && pocket_uart2_loopback(256) == -1);
    for (unsigned id = U2TXD_OUT_IDX; id <= U2DTR_OUT_IDX; ++id) {
        matrix[48] = id;
        assert(pocket_uart2_loopback(42) == -1);
    }
    assert(!installs && !writes && !deletes);
    for (fail = BUSY; fail <= REMOVE; ++fail) {
        matrix[48] = 0;
        installs = writes = deletes = disables = 0;
        assert(pocket_uart2_loopback(42) == -1);
        assert(installs == (fail != BUSY) && deletes == (fail > INSTALL));
        assert(disables == (fail > ENABLE) && writes == (fail >= WRITE));
    }
    fail = 0;
    for (int i = 0; i <= 255; ++i) assert(pocket_uart2_loopback(i) == i);
    puts("PASS UART2 mock: 256 bytes, invalid input, TX/RTS/DTR routes, ownership, timeout, mismatch, teardown");
}
