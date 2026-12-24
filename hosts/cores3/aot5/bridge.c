// Called synchronously by the compiled model on the sole app task.
// The BSP retains ownership of I2C1. No handles cross the ABI.
#include "cores3_sensor.h"
int32_t pocket_i2c_bmi270_id(void) {
    static i2c_master_dev_handle_t device;
    static unsigned reads;
    const i2c_device_config_t config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = 0x69,
        .scl_speed_hz = 400000,
    };
    uint8_t reg = 0x00, value = 0;
    i2c_master_bus_handle_t bus = cores3_bus();
    if (!bus || !cores3_readable(config.device_address, reg, 1)) return -1;
    esp_err_t status = ESP_OK, removed = ESP_OK;
    if (!device) {
        i2c_master_dev_handle_t opened = NULL;
        status = i2c_master_bus_add_device(bus, &config, &opened);
        if (status == ESP_OK) device = opened;
    }
    if (status == ESP_OK) {
        status = i2c_master_transmit_receive(device, &reg, 1, &value, 1, 20);
        // IDF may refuse removal while touch is active. Retain one fixed
        // endpoint for reuse, as in the existing JS lease implementation.
        removed = i2c_master_bus_rm_device(device);
        if (removed == ESP_OK) device = NULL;
    }
    ESP_LOGI("aot5", "BMI270 read=%u reg=0x00 value=%u status=%d remove=%d",
             ++reads, (unsigned)value, (int)status, (int)removed);
    if (status != ESP_OK) return -1;
    return value;
}

#ifdef AOT5_JUMPER
#include "driver/gpio.h"
#include "soc/gpio_reg.h"
#include "soc/soc.h"
#include "soc/gpio_sig_map.h"
static bool jumper_armed;
int32_t pocket_digital_read(void) {
    jumper_armed = false;
    const gpio_config_t input = {
        .pin_bit_mask = 1ULL << GPIO_NUM_2, .mode = GPIO_MODE_INPUT,
    };
    if ((REG_READ(GPIO_ENABLE_REG) & ((1ULL << GPIO_NUM_1) | input.pin_bit_mask)) ||
        REG_GET_FIELD(GPIO_FUNC1_OUT_SEL_CFG_REG, GPIO_FUNC1_OUT_SEL) != SIG_GPIO_OUT_IDX ||
        REG_GET_FIELD(GPIO_FUNC2_OUT_SEL_CFG_REG, GPIO_FUNC2_OUT_SEL) != SIG_GPIO_OUT_IDX ||
        gpio_config(&input) != ESP_OK)
        return -1;
    jumper_armed = true;
    int level = gpio_get_level(GPIO_NUM_2);
    ESP_LOGI("aot5", "Digital pin=2 level=%d", level);
    return level;
}
#else
// Board virtual input 100 reports the last physical touch sample.
int32_t pocket_digital_read(void) {
    portENTER_CRITICAL(&touch_lock);
    bool down = touches.sampled.down;
    portEXIT_CRITICAL(&touch_lock);
    ESP_LOGI("aot5", "Digital pin=100 down=%d", (int)down);
    return down;
}
#endif
