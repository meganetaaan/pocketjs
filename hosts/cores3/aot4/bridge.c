// Called synchronously by the compiled model on the sole app task.
// The BSP retains ownership of I2C1. No handles cross the ABI.
#include "cores3_sensor.h"
int32_t pocket_smbus_si12t_output1(void) {
    static i2c_master_dev_handle_t device;
    static unsigned reads;
    const i2c_device_config_t config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = 0x68,
        .scl_speed_hz = 100000,
    };
    uint8_t reg = 0x10, value = 0;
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
    ESP_LOGI("aot4", "Si12T read=%u reg=0x10 value=%u status=%d remove=%d",
             ++reads, (unsigned)value, (int)status, (int)removed);
    if (status != ESP_OK) return -1;
    si12t_sample sample = decode_si12t(value);
    ESP_LOGI("aot4", "channels=%u,%u,%u", sample.ch0, sample.ch1, sample.ch2);
    return value;
}
