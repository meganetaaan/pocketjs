#include "cores3.h"
#include "cores3_touch.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_lcd_io_spi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define SD_CS GPIO_NUM_4
#define LCD_CS GPIO_NUM_3
#define LCD_DC GPIO_NUM_35
#define SCK GPIO_NUM_36
#define MOSI GPIO_NUM_37
#define SDA GPIO_NUM_12
#define SCL GPIO_NUM_11
#define TIMEOUT_MS 30
static i2c_master_bus_handle_t bus;
static i2c_master_dev_handle_t pmu, expander, touch;
static esp_lcd_panel_handle_t panel;
static esp_lcd_panel_io_handle_t io;
static bool spi_owned, sd_reserved, ready;

esp_lcd_panel_handle_t cores3_panel(void) { return ready ? panel : NULL; }
esp_lcd_panel_io_handle_t cores3_io(void) { return ready ? io : NULL; }
i2c_master_bus_handle_t cores3_bus(void) { return ready ? bus : NULL; }

#define TRY(call) do { esp_err_t rc = (call); if (rc != ESP_OK) return rc; } while (0)

static esp_err_t attach(uint8_t address, i2c_master_dev_handle_t *dev)
{
    const i2c_device_config_t config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = address,
        .scl_speed_hz = 400000,
    };
    return i2c_master_bus_add_device(bus, &config, dev);
}

static esp_err_t set_bits(i2c_master_dev_handle_t dev, uint8_t reg,
                          uint8_t mask, uint8_t value)
{
    uint8_t data[2] = {reg, 0};
    TRY(i2c_master_transmit_receive(dev, &reg, 1, data + 1, 1, TIMEOUT_MS));
    data[1] = (data[1] & ~mask) | (value & mask);
    return i2c_master_transmit(dev, data, sizeof(data), TIMEOUT_MS);
}

esp_err_t cores3_speaker_enable(bool high)
{
    if (!ready || !expander) return ESP_ERR_INVALID_STATE;
    const uint8_t speaker = 1u << 2;
    TRY(set_bits(expander, 0x02, speaker, high ? speaker : 0));
    return set_bits(expander, 0x04, speaker, 0);
}

static esp_err_t start_board(void)
{
    const i2c_master_bus_config_t config = {
        .i2c_port = I2C_NUM_1, .sda_io_num = SDA, .scl_io_num = SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT, .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    TRY(i2c_new_master_bus(&config, &bus));
    TRY(attach(0x34, &pmu));
    TRY(attach(0x58, &expander));
    TRY(attach(0x38, &touch));

    // Program only the display/touch reset outputs, leaving amplifier,
    // camera, power path, charger and external rails under separate control.
    TRY(set_bits(expander, 0x02, 1, 0));
    TRY(set_bits(expander, 0x03, 2, 0));
    TRY(set_bits(expander, 0x12, 1, 1));
    TRY(set_bits(expander, 0x13, 2, 2));
    TRY(set_bits(expander, 0x04, 1, 0));
    TRY(set_bits(expander, 0x05, 2, 0));
    vTaskDelay(pdMS_TO_TICKS(25) + 1);
    TRY(set_bits(expander, 0x02, 1, 1));
    TRY(set_bits(expander, 0x03, 2, 2));
    vTaskDelay(pdMS_TO_TICKS(125) + 1);

    // GPIO35 is also SD MISO. Keep the card deselected while driving D/C.
    TRY(gpio_set_level(SD_CS, 1));
    TRY(gpio_set_direction(SD_CS, GPIO_MODE_OUTPUT));
    sd_reserved = true;
    const spi_bus_config_t spi = {
        .mosi_io_num = MOSI, .sclk_io_num = SCK, .miso_io_num = -1,
        .quadwp_io_num = -1, .quadhd_io_num = -1,
        .max_transfer_sz = 320 * 32 * 2,
    };
    TRY(spi_bus_initialize(SPI3_HOST, &spi, SPI_DMA_CH_AUTO));
    spi_owned = true;
    const esp_lcd_panel_io_spi_config_t link = {
        .cs_gpio_num = LCD_CS, .dc_gpio_num = LCD_DC, .spi_mode = 0,
        .pclk_hz = 40000000, .trans_queue_depth = 4,
        .lcd_cmd_bits = 8, .lcd_param_bits = 8,
    };
    TRY(esp_lcd_new_panel_io_spi(SPI3_HOST, &link, &io));
    const esp_lcd_panel_dev_config_t screen = {
        .reset_gpio_num = -1, .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_BGR,
        .bits_per_pixel = 16,
    };
    // Use IDF's common DCS CASET/RASET/RAMWR implementation for drawing.
    // Initialize the ILI9342C explicitly rather than sending ST7789 init.
    TRY(esp_lcd_new_panel_st7789(io, &screen, &panel));
    static const struct {
        uint8_t cmd, count, data[3];
    } init[] = {
        {0xc8, 3, {0xff, 0x93, 0x42}}, {0xc0, 2, {0x12, 0x12}},
        {0xc1, 1, {3}}, {0xb0, 1, {0xe0}}, {0xf6, 3, {0, 1, 1}},
        {0x36, 1, {8}}, {0x3a, 1, {0x55}}, {0xb6, 3, {8, 0x82, 0x27}},
    };
    for (size_t i = 0; i < sizeof(init)/sizeof(init[0]); ++i)
        TRY(esp_lcd_panel_io_tx_param(io, init[i].cmd, init[i].data, init[i].count));
    TRY(esp_lcd_panel_io_tx_param(io, 0x11, NULL, 0));
    vTaskDelay(pdMS_TO_TICKS(125) + 1);
    TRY(esp_lcd_panel_invert_color(panel, true));
    TRY(esp_lcd_panel_disp_on_off(panel, true));

    uint8_t reg = 2, status;
    TRY(i2c_master_transmit_receive(touch, &reg, 1, &status, 1, TIMEOUT_MS));
    TRY(set_bits(pmu, 0x99, 0x1f, 25));
    return set_bits(pmu, 0x90, 0x80, 0x80);
}

esp_err_t cores3_init(void)
{
    if (bus) return ESP_ERR_INVALID_STATE;
    esp_err_t result = start_board();
    ready = result == ESP_OK;
    if (!ready) cores3_deinit();
    return result;
}

esp_err_t cores3_touch(bool *pressed, int *x, int *y)
{
    if (!pressed || !x || !y) return ESP_ERR_INVALID_ARG;
    if (!ready) return ESP_ERR_INVALID_STATE;
    uint8_t reg = 2, data[5];
    TRY(i2c_master_transmit_receive(touch, &reg, 1, data, sizeof(data), TIMEOUT_MS));
    return cores3_decode_touch(data, pressed, x, y) ? ESP_OK : ESP_ERR_INVALID_RESPONSE;
}

esp_err_t cores3_deinit(void)
{
    esp_err_t result = ready ? set_bits(pmu, 0x90, 0x80, 0) : ESP_OK;
    ready = false;
    if (panel) {
        esp_err_t off = esp_lcd_panel_disp_on_off(panel, false);
        if (result == ESP_OK) result = off;
        TRY(esp_lcd_panel_del(panel));
        panel = NULL;
    }
    if (io) { TRY(esp_lcd_panel_io_del(io)); io = NULL; }
    if (spi_owned) { TRY(spi_bus_free(SPI3_HOST)); spi_owned = false; }
    if (sd_reserved) { TRY(gpio_reset_pin(SD_CS)); sd_reserved = false; }
    if (touch) { TRY(i2c_master_bus_rm_device(touch)); touch = NULL; }
    if (expander) { TRY(i2c_master_bus_rm_device(expander)); expander = NULL; }
    if (pmu) { TRY(i2c_master_bus_rm_device(pmu)); pmu = NULL; }
    if (bus) { TRY(i2c_del_master_bus(bus)); bus = NULL; }
    return result;
}
