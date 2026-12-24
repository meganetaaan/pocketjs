// The single-task fixture owns LEDC. Only AOT5_JUMPER routes a pad.
#include <stdbool.h>
#include <stdint.h>
#ifndef AOT5_PWM_TEST
#include "driver/ledc.h"
#ifdef AOT5_JUMPER
#include "driver/gpio.h"
#include "esp_timer.h"
#endif
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "soc/gpio_reg.h"
#include "soc/gpio_sig_map.h"
#include "soc/soc.h"
#include "soc/soc_caps.h"
#if !CONFIG_IDF_TARGET_ESP32S3
#error "Internal LEDC fixture requires ESP32-S3"
#endif
#endif

static bool ledc_unmapped(void) {
    for (unsigned pin = 0; pin < SOC_GPIO_PIN_COUNT; ++pin) {
        uint32_t signal = REG_GET_FIELD(GPIO_FUNC0_OUT_SEL_CFG_REG + pin * 4,
                                        GPIO_FUNC0_OUT_SEL);
        if (signal >= LEDC_LS_SIG_OUT0_IDX && signal <= LEDC_LS_SIG_OUT7_IDX)
            return false;
    }
    return true;
}

#ifdef AOT5_JUMPER
static bool jumper_read(void) {
    const gpio_config_t inputs = {
        .pin_bit_mask = (1ULL << GPIO_NUM_1) | (1ULL << GPIO_NUM_2),
        .mode = GPIO_MODE_INPUT,
    };
    if ((REG_READ(GPIO_ENABLE_REG) & inputs.pin_bit_mask) ||
        REG_GET_FIELD(GPIO_FUNC1_OUT_SEL_CFG_REG, GPIO_FUNC1_OUT_SEL) != SIG_GPIO_OUT_IDX ||
        REG_GET_FIELD(GPIO_FUNC2_OUT_SEL_CFG_REG, GPIO_FUNC2_OUT_SEL) != SIG_GPIO_OUT_IDX)
        return false;

    unsigned high = 0, low = 0, rising = 0, falling = 0, elapsed = 0;
    esp_err_t status = gpio_config(&inputs);
    if (status == ESP_OK)
        status = ledc_set_pin(GPIO_NUM_1, LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1);
    if (status == ESP_OK &&
        REG_GET_FIELD(GPIO_FUNC1_OUT_SEL_CFG_REG, GPIO_FUNC1_OUT_SEL) == LEDC_LS_SIG_OUT1_IDX) {
        int previous = gpio_get_level(GPIO_NUM_2);
        int64_t start = esp_timer_get_time();
        do {
            int value = gpio_get_level(GPIO_NUM_2);
            if (value) ++high;
            else ++low;
            if (value != previous) {
                if (value) ++rising;
                else ++falling;
            }
            previous = value;
            elapsed = (unsigned)(esp_timer_get_time() - start);
        } while (elapsed < 12000);
    }

    const ledc_channel_config_t detach = {
        .speed_mode = LEDC_LOW_SPEED_MODE, .channel = LEDC_CHANNEL_1, .deconfigure = true,
    };
    esp_err_t off = ledc_channel_config(&detach);
    esp_err_t restored = gpio_config(&inputs);
    // IDF 6.1 disables the output but may leave its signal selector in place.
    if (REG_GET_FIELD(GPIO_FUNC1_OUT_SEL_CFG_REG, GPIO_FUNC1_OUT_SEL) == LEDC_LS_SIG_OUT1_IDX)
        REG_SET_FIELD(GPIO_FUNC1_OUT_SEL_CFG_REG, GPIO_FUNC1_OUT_SEL, SIG_GPIO_OUT_IDX);
    bool idle = !(REG_READ(GPIO_ENABLE_REG) & inputs.pin_bit_mask) && ledc_unmapped();
    bool pass = status == ESP_OK && off == ESP_OK && restored == ESP_OK && idle &&
                high && low && rising >= 8 && rising <= 13 && falling >= 8 && falling <= 13;
    ESP_LOGI("aot5", "G1-G2 us=%u high=%u low=%u rising=%u falling=%u route=%d off=%d input=%d idle=%d pass=%d",
             elapsed, high, low, rising, falling, (int)status, (int)off, (int)restored,
             (int)idle, (int)pass);
    return pass;
}
#endif

int32_t pocket_pwm_write(int32_t duty) {
#ifdef AOT5_JUMPER
    if (!jumper_armed) return -1;
    jumper_armed = false;
#endif
    const ledc_mode_t speed = LEDC_LOW_SPEED_MODE;
    const ledc_timer_t timer = LEDC_TIMER_1;
    const ledc_channel_t channel = LEDC_CHANNEL_1;
    ledc_timer_config_t config = {
        .speed_mode = speed, .timer_num = timer, .freq_hz = 1000,
        .duty_resolution = LEDC_TIMER_8_BIT, .clk_cfg = LEDC_AUTO_CLK,
    };
    if (duty < 0 || duty > 255 || !ledc_unmapped()) {
        ESP_LOGE("aot5", "PWM rejected duty=%d", (int)duty);
        return -1;
    }
    esp_err_t status = ledc_timer_config(&config);
    if (status != ESP_OK) {
        ESP_LOGE("aot5", "PWM timer=%d", (int)status);
        return -1;
    }
    unsigned hz = ledc_get_freq(speed, timer);
    int actual = -1;
    status = ledc_bind_channel_timer(speed, channel, timer);
    if (status == ESP_OK) status = ledc_set_duty(speed, channel, (uint32_t)duty);
    if (status == ESP_OK && hz == 1000 && ledc_unmapped()) {
        status = ledc_update_duty(speed, channel);
        if (status == ESP_OK) {
            // Duty takes effect at the next timer cycle.
            vTaskDelay(pdMS_TO_TICKS(2) + 1);
            actual = (int)ledc_get_duty(speed, channel);
        }
    }
#ifdef AOT5_JUMPER
    // Drive only the 50% test vector, after internal readback succeeds.
    if (actual != 128 || duty != 128 || !jumper_read()) status = ESP_FAIL;
#endif
    esp_err_t stopped = ledc_stop(speed, channel, 0);
    esp_err_t paused = ledc_timer_pause(speed, timer);
    config.deconfigure = true;
    esp_err_t removed = ledc_timer_config(&config);
    bool unmapped = ledc_unmapped();
    bool pass = actual == duty && status == ESP_OK && stopped == ESP_OK &&
                paused == ESP_OK && removed == ESP_OK && unmapped;
    ESP_LOGI("aot5", "PWM hz=%u duty=%d actual=%d status=%d stop=%d pause=%d delete=%d unmapped=%d pass=%d",
             hz, (int)duty, actual, (int)status, (int)stopped, (int)paused,
             (int)removed, (int)unmapped, (int)pass);
    return pass ? actual : -1;
}
