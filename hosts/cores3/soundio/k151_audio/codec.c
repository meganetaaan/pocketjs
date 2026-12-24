#include "codec.h"
#include "cores3.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define TRY(call) do { esp_err_t rc = (call); if (rc != ESP_OK) return rc; } while (0)
static i2c_master_dev_handle_t amp, adc;
static bool isolated, enabled, capturing, amp_ready, adc_ready;

static esp_err_t attach(uint8_t addr, i2c_master_dev_handle_t *device)
{
    if (*device) return ESP_OK;
    const i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = addr,
        .scl_speed_hz = 400000,
    };
    return i2c_master_bus_add_device(cores3_bus(), &cfg, device);
}

static esp_err_t write_reg(i2c_master_dev_handle_t dev, uint8_t reg, uint16_t value)
{
    uint8_t cmd[] = {reg, value >> 8, value};
    if (dev != amp) cmd[1] = value;
    return i2c_master_transmit(dev, cmd, dev == amp ? 3 : 2, 30);
}

static esp_err_t verify(i2c_master_dev_handle_t dev, uint8_t reg, uint16_t expected)
{
    uint8_t data[2];
    TRY(i2c_master_transmit_receive(dev, &reg, 1, data, dev == amp ? 2 : 1, 30));
    unsigned actual = dev == amp ? (data[0] << 8) | data[1] : data[0];
    if (actual == expected) return ESP_OK;
    ESP_LOGE("codec", "reg=%02x actual=%04x expected=%04x", reg, actual, expected);
    return ESP_ERR_INVALID_RESPONSE;
}

static esp_err_t configure(void)
{
    TRY(attach(0x36, &amp));
    TRY(attach(0x40, &adc));
    TRY(cores3_speaker_enable(false));
    vTaskDelay(pdMS_TO_TICKS(5) + 1);
    TRY(cores3_speaker_enable(true));
    vTaskDelay(pdMS_TO_TICKS(10) + 1);
    TRY(write_reg(amp, 0, 0x55aa));
    TRY(write_reg(amp, 5, 0x0018));
    amp_ready = true;
    TRY(write_reg(amp, 6, 0x14c8));
    TRY(write_reg(amp, 0x0c, 0x4064));
    TRY(write_reg(amp, 0x61, 0x0673));
    TRY(write_reg(amp, 4, isolated ? 0x4043 : 0x4040));
    TRY(verify(amp, 5, 0x0018));
    TRY(verify(amp, 6, 0x14c8));
    TRY(verify(amp, 0x0c, 0x4064));

    static const uint8_t setup[][2] = {
        {0,0xff}, {0,0x41}, {1,0x1f}, {8,0x10}, {9,0x30}, {10,0x30},
        {0x23,0x2a}, {0x22,0x0a}, {0x20,0x0a}, {0x21,0x2a},
        {0x40,0x42}, {0x41,0x70}, {0x42,0x70},
        {2,0xc1}, {7,0x20}, {4,1}, {5,0}, {0x11,0x60},
        {0x43,0x18}, {0x44,0x18}, {0x47,0}, {0x48,0}, {0x4c,0xff}
    };
    adc_ready = true;
    for (size_t i = 0; i < sizeof(setup)/sizeof(setup[0]); ++i)
        TRY(write_reg(adc, setup[i][0], setup[i][1]));
    TRY(write_reg(adc, 0x4b, 0xff));
    TRY(write_reg(adc, 1, 0x7f));
    TRY(write_reg(adc, 6, 7));
    TRY(write_reg(adc, 0, 0x71));
    TRY(write_reg(adc, 0, 0x41));
    TRY(verify(adc, 0x11, 0x60));
    TRY(verify(adc, 2, 0xc1));
    TRY(verify(adc, 6, 7));
    ESP_LOGI("codec", "readback AW88298 mute=1 vol=4064 ES7210 bits=16 isolated=%d", isolated);
    return ESP_OK;
}

esp_err_t codec_open(bool loopback)
{
    if (!cores3_bus()) return ESP_ERR_INVALID_STATE;
    isolated = loopback;
#ifdef K151_AUDIO_DEMO
    isolated = true;
#endif
    esp_err_t rc = configure();
    if (rc != ESP_OK) codec_close();
    return rc;
}

static esp_err_t stop_input(void)
{
    esp_err_t rc = write_reg(adc, 6, 7);
    if (write_reg(adc, 0x4b, 0xff) != ESP_OK) rc = ESP_FAIL;
    if (write_reg(adc, 1, 0x7f) != ESP_OK) rc = ESP_FAIL;
    capturing = false;
    return rc;
}

esp_err_t codec_input(bool capture)
{
    if (!adc_ready) return ESP_ERR_INVALID_STATE;
    if (isolated || capturing == capture) return ESP_OK;
    if (!capture) return stop_input();
    esp_err_t rc = write_reg(adc, 0x4b, 0);
    if (rc == ESP_OK) rc = write_reg(adc, 1, 0x14);
    if (rc == ESP_OK) rc = write_reg(adc, 6, 0);
    if (rc == ESP_OK) rc = verify(adc, 6, 0);
    if (rc != ESP_OK) {
        stop_input();
        return rc;
    }
    capturing = true;
    return ESP_OK;
}

esp_err_t codec_output(bool audible)
{
    if (!amp_ready) return ESP_ERR_INVALID_STATE;
    if (isolated || enabled == audible) return ESP_OK;
    uint16_t value = audible ? 8 : 0x18;
    esp_err_t rc = write_reg(amp, 5, value);
    if (rc == ESP_OK) rc = verify(amp, 5, value);
    if (rc != ESP_OK) {
        write_reg(amp, 5, 0x18);
        cores3_speaker_enable(false);
        amp_ready = enabled = false;
        return rc;
    }
    enabled = audible;
    return ESP_OK;
}

esp_err_t codec_close(void)
{
    esp_err_t rc = ESP_OK;
    if (amp_ready) rc = write_reg(amp, 5, 0x18);
    if (cores3_speaker_enable(false) != ESP_OK) rc = ESP_FAIL;
    if (adc_ready && stop_input() != ESP_OK) rc = ESP_FAIL;
    enabled = amp_ready = adc_ready = false;
    i2c_master_dev_handle_t *slots[] = {&amp, &adc};
    for (unsigned i = 0; i < 2; ++i) {
        if (!*slots[i]) continue;
        esp_err_t removed = i2c_master_bus_rm_device(*slots[i]);
        if (removed == ESP_OK) *slots[i] = NULL;
        else rc = removed;
    }
    return rc;
}
