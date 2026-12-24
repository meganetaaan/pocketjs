// Single app-task fixture. UART2 has no pin assignments in this image.
#include <stdbool.h>
#include <stdint.h>
#ifndef AOT5_UART_TEST
#include "driver/uart.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "soc/gpio_reg.h"
#include "soc/gpio_sig_map.h"
#include "soc/soc.h"
#include "soc/soc_caps.h"
#if !CONFIG_IDF_TARGET_ESP32S3
#error "UART2 loopback requires the ESP32-S3 fixture"
#endif
#endif

static bool uart2_unmapped(void) {
    for (unsigned pin = 0; pin < SOC_GPIO_PIN_COUNT; ++pin) {
        uint32_t signal = REG_GET_FIELD(GPIO_FUNC0_OUT_SEL_CFG_REG + pin * 4,
                                        GPIO_FUNC0_OUT_SEL);
        if (signal == U2TXD_OUT_IDX || signal == U2RTS_OUT_IDX || signal == U2DTR_OUT_IDX)
            return false;
    }
    return true;
}

int32_t pocket_uart2_loopback(int32_t byte) {
    const uart_port_t port = UART_NUM_2;
    const uart_config_t config = {
        .baud_rate = 115200, .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE, .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE, .source_clk = UART_SCLK_DEFAULT,
    };
    if (byte < 0 || byte > 255 || uart_is_driver_installed(port) || !uart2_unmapped()) {
        ESP_LOGE("aot5", "UART2 rejected tx=%d", (int)byte);
        return -1;
    }
    esp_err_t installed = uart_driver_install(port, 512, 0, 0, NULL, 0);
    if (installed != ESP_OK) {
        ESP_LOGE("aot5", "UART2 install=%d", (int)installed);
        return -1;
    }
    uint8_t tx = (uint8_t)byte, rx;
    int sent = 0, received = -1;
    const TickType_t timeout = pdMS_TO_TICKS(30) + 1;
    bool loop = uart_param_config(port, &config) == ESP_OK &&
                uart_set_loop_back(port, true) == ESP_OK;
    if (loop && uart2_unmapped() && uart_flush_input(port) == ESP_OK) {
        sent = uart_tx_chars(port, (const char *)&tx, 1);
        if (sent == 1 && uart_wait_tx_done(port, timeout) == ESP_OK &&
            uart_read_bytes(port, &rx, 1, timeout) == 1)
            received = rx;
    }
    esp_err_t off = loop ? uart_set_loop_back(port, false) : ESP_OK;
    esp_err_t removed = uart_driver_delete(port);
    bool pass = received == byte && off == ESP_OK && removed == ESP_OK;
    ESP_LOGI("aot5", "UART2 tx=%u sent=%d rx=%d off=%d delete=%d pass=%d",
             (unsigned)tx, sent, received, (int)off, (int)removed, (int)pass);
    return pass ? received : -1;
}
