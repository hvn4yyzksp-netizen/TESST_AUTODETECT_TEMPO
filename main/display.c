#include "display.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "board_config.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define DISPLAY_TAG "display"

#define LCD_CMD_SWRESET 0x01
#define LCD_CMD_SLPOUT  0x11
#define LCD_CMD_GAMSET  0x26
#define LCD_CMD_DISPOFF 0x28
#define LCD_CMD_DISPON  0x29
#define LCD_CMD_CASET   0x2A
#define LCD_CMD_PASET   0x2B
#define LCD_CMD_RAMWR   0x2C
#define LCD_CMD_MADCTL  0x36
#define LCD_CMD_PIXFMT  0x3A
#define LCD_CMD_FRMCTR1 0xB1
#define LCD_CMD_DFUNCTR 0xB6
#define LCD_CMD_PWCTR1  0xC0
#define LCD_CMD_PWCTR2  0xC1
#define LCD_CMD_VMCTR1  0xC5
#define LCD_CMD_VMCTR2  0xC7
#define LCD_CMD_GMCTRP1 0xE0
#define LCD_CMD_GMCTRN1 0xE1

#define LCD_MADCTL_MY   0x80
#define LCD_MADCTL_MX   0x40
#define LCD_MADCTL_MV   0x20
#define LCD_MADCTL_BGR  0x08

#define FONT_WIDTH 5
#define FONT_HEIGHT 7
#define FONT_SPACING 1

#define COLOR_BACKGROUND 0x0841
#define COLOR_PANEL      0x10A2
#define COLOR_DIVIDER    0x4208
#define COLOR_TEXT       0xFFFF
#define COLOR_MUTED      0xAD55
#define COLOR_ACCENT     0xFBE0
#define COLOR_GOOD       0x4FEA
#define COLOR_WARN       0xFD20

typedef struct {
    char character;
    uint8_t columns[FONT_WIDTH];
} glyph_t;

static const glyph_t s_font[] = {
    {' ', {0x00, 0x00, 0x00, 0x00, 0x00}},
    {'%', {0x63, 0x13, 0x08, 0x64, 0x63}},
    {'[', {0x00, 0x7F, 0x41, 0x41, 0x00}},
    {']', {0x00, 0x41, 0x41, 0x7F, 0x00}},
    {'.', {0x00, 0x60, 0x60, 0x00, 0x00}},
    {':', {0x00, 0x36, 0x36, 0x00, 0x00}},
    {'0', {0x3E, 0x51, 0x49, 0x45, 0x3E}},
    {'1', {0x00, 0x42, 0x7F, 0x40, 0x00}},
    {'2', {0x62, 0x51, 0x49, 0x49, 0x46}},
    {'3', {0x22, 0x41, 0x49, 0x49, 0x36}},
    {'4', {0x18, 0x14, 0x12, 0x7F, 0x10}},
    {'5', {0x2F, 0x49, 0x49, 0x49, 0x31}},
    {'6', {0x3E, 0x49, 0x49, 0x49, 0x32}},
    {'7', {0x01, 0x71, 0x09, 0x05, 0x03}},
    {'8', {0x36, 0x49, 0x49, 0x49, 0x36}},
    {'9', {0x26, 0x49, 0x49, 0x49, 0x3E}},
    {'A', {0x7E, 0x11, 0x11, 0x11, 0x7E}},
    {'B', {0x7F, 0x49, 0x49, 0x49, 0x36}},
    {'C', {0x3E, 0x41, 0x41, 0x41, 0x22}},
    {'D', {0x7F, 0x41, 0x41, 0x22, 0x1C}},
    {'E', {0x7F, 0x49, 0x49, 0x49, 0x41}},
    {'F', {0x7F, 0x09, 0x09, 0x09, 0x01}},
    {'G', {0x3E, 0x41, 0x49, 0x49, 0x7A}},
    {'H', {0x7F, 0x08, 0x08, 0x08, 0x7F}},
    {'I', {0x00, 0x41, 0x7F, 0x41, 0x00}},
    {'K', {0x7F, 0x08, 0x14, 0x22, 0x41}},
    {'L', {0x7F, 0x40, 0x40, 0x40, 0x40}},
    {'M', {0x7F, 0x02, 0x0C, 0x02, 0x7F}},
    {'N', {0x7F, 0x04, 0x08, 0x10, 0x7F}},
    {'O', {0x3E, 0x41, 0x41, 0x41, 0x3E}},
    {'P', {0x7F, 0x09, 0x09, 0x09, 0x06}},
    {'R', {0x7F, 0x09, 0x19, 0x29, 0x46}},
    {'S', {0x26, 0x49, 0x49, 0x49, 0x32}},
    {'T', {0x01, 0x01, 0x7F, 0x01, 0x01}},
    {'U', {0x3F, 0x40, 0x40, 0x40, 0x3F}},
    {'V', {0x1F, 0x20, 0x40, 0x20, 0x1F}},
    {'W', {0x7F, 0x20, 0x18, 0x20, 0x7F}},
    {'Y', {0x07, 0x08, 0x70, 0x08, 0x07}},
};

static const char *s_state_label = "SEARCHING";
static int s_bpm = 0;
static int s_confidence = 0;
static int s_input_level = 0;
static int s_noise_level = 0;
static bool s_has_output = false;
static bool s_display_ready = false;
static spi_device_handle_t s_lcd_spi = NULL;
static uint16_t s_framebuffer[BOARD_LCD_WIDTH * BOARD_LCD_HEIGHT];
static uint16_t s_scanline[BOARD_LCD_WIDTH];

static const glyph_t *find_glyph(char c)
{
    if (c >= 'a' && c <= 'z') {
        c = (char)(c - 'a' + 'A');
    }

    for (size_t i = 0; i < sizeof(s_font) / sizeof(s_font[0]); ++i) {
        if (s_font[i].character == c) {
            return &s_font[i];
        }
    }

    return &s_font[0];
}

static void lcd_send(bool is_data, const void *data, size_t len)
{
    if (!s_lcd_spi || !data || len == 0) {
        return;
    }

    gpio_set_level(BOARD_LCD_PIN_DC, is_data ? 1 : 0);

    spi_transaction_t transaction = {
        .length = len * 8,
        .tx_buffer = data,
    };
    ESP_ERROR_CHECK(spi_device_polling_transmit(s_lcd_spi, &transaction));
}

static void lcd_command(uint8_t command)
{
    lcd_send(false, &command, 1);
}

static void lcd_data(const void *data, size_t len)
{
    lcd_send(true, data, len);
}

static void lcd_set_address_window(int x0, int y0, int x1, int y1)
{
    uint8_t data[4];

    lcd_command(LCD_CMD_CASET);
    data[0] = (uint8_t)(x0 >> 8);
    data[1] = (uint8_t)x0;
    data[2] = (uint8_t)(x1 >> 8);
    data[3] = (uint8_t)x1;
    lcd_data(data, sizeof(data));

    lcd_command(LCD_CMD_PASET);
    data[0] = (uint8_t)(y0 >> 8);
    data[1] = (uint8_t)y0;
    data[2] = (uint8_t)(y1 >> 8);
    data[3] = (uint8_t)y1;
    lcd_data(data, sizeof(data));

    lcd_command(LCD_CMD_RAMWR);
}

static void lcd_init_panel(void)
{
    static const uint8_t pixfmt = 0x55;
    static const uint8_t gamma = 0x01;
    static const uint8_t frmctr1[] = {0x00, 0x1B};
    static const uint8_t pwctr1[] = {0x23};
    static const uint8_t pwctr2[] = {0x10};
    static const uint8_t vmctr1[] = {0x2B, 0x2B};
    static const uint8_t vmctr2[] = {0xC0};
    static const uint8_t dfunctr[] = {0x0A, 0xA2};
    static const uint8_t positive_gamma[] = {
        0x0F, 0x31, 0x2B, 0x0C, 0x0E, 0x08, 0x4E, 0xF1,
        0x37, 0x07, 0x10, 0x03, 0x0E, 0x09, 0x00
    };
    static const uint8_t negative_gamma[] = {
        0x00, 0x0E, 0x14, 0x03, 0x11, 0x07, 0x31, 0xC1,
        0x48, 0x08, 0x0F, 0x0C, 0x31, 0x36, 0x0F
    };
    static const uint8_t madctl = LCD_MADCTL_BGR;

    lcd_command(LCD_CMD_SWRESET);
    vTaskDelay(pdMS_TO_TICKS(150));

    lcd_command(LCD_CMD_DISPOFF);
    lcd_command(LCD_CMD_PWCTR1);
    lcd_data(pwctr1, sizeof(pwctr1));
    lcd_command(LCD_CMD_PWCTR2);
    lcd_data(pwctr2, sizeof(pwctr2));
    lcd_command(LCD_CMD_VMCTR1);
    lcd_data(vmctr1, sizeof(vmctr1));
    lcd_command(LCD_CMD_VMCTR2);
    lcd_data(vmctr2, sizeof(vmctr2));
    lcd_command(LCD_CMD_MADCTL);
    lcd_data(&madctl, sizeof(madctl));
    lcd_command(LCD_CMD_PIXFMT);
    lcd_data(&pixfmt, sizeof(pixfmt));
    lcd_command(LCD_CMD_FRMCTR1);
    lcd_data(frmctr1, sizeof(frmctr1));
    lcd_command(LCD_CMD_DFUNCTR);
    lcd_data(dfunctr, sizeof(dfunctr));
    lcd_command(LCD_CMD_GAMSET);
    lcd_data(&gamma, sizeof(gamma));
    lcd_command(LCD_CMD_GMCTRP1);
    lcd_data(positive_gamma, sizeof(positive_gamma));
    lcd_command(LCD_CMD_GMCTRN1);
    lcd_data(negative_gamma, sizeof(negative_gamma));
    lcd_command(LCD_CMD_SLPOUT);
    vTaskDelay(pdMS_TO_TICKS(120));
    lcd_command(LCD_CMD_DISPON);
    vTaskDelay(pdMS_TO_TICKS(20));
}

static void fill_rect(int x, int y, int w, int h, uint16_t color)
{
    if (w <= 0 || h <= 0) {
        return;
    }

    if (x < 0) {
        w += x;
        x = 0;
    }
    if (y < 0) {
        h += y;
        y = 0;
    }
    if (x + w > BOARD_LCD_WIDTH) {
        w = BOARD_LCD_WIDTH - x;
    }
    if (y + h > BOARD_LCD_HEIGHT) {
        h = BOARD_LCD_HEIGHT - y;
    }
    if (w <= 0 || h <= 0) {
        return;
    }

    for (int row = 0; row < h; ++row) {
        uint16_t *dest = &s_framebuffer[(y + row) * BOARD_LCD_WIDTH + x];
        for (int col = 0; col < w; ++col) {
            dest[col] = color;
        }
    }
}

static void draw_glyph(int x, int y, char c, int scale, uint16_t fg, uint16_t bg)
{
    const glyph_t *glyph = find_glyph(c);

    for (int col = 0; col < FONT_WIDTH; ++col) {
        uint8_t bits = glyph->columns[col];
        for (int row = 0; row < FONT_HEIGHT; ++row) {
            uint16_t color = (bits & (1U << row)) ? fg : bg;
            fill_rect(x + col * scale, y + row * scale, scale, scale, color);
        }
    }
}

static int text_width(const char *text, int scale)
{
    size_t len = strlen(text);
    if (len == 0) {
        return 0;
    }
    return (int)(len * (FONT_WIDTH * scale + FONT_SPACING * scale) - FONT_SPACING * scale);
}

static void draw_text(int x, int y, const char *text, int scale, uint16_t fg, uint16_t bg)
{
    int cursor_x = x;

    for (size_t i = 0; text[i] != '\0'; ++i) {
        draw_glyph(cursor_x, y, text[i], scale, fg, bg);
        cursor_x += FONT_WIDTH * scale + FONT_SPACING * scale;
    }
}

static void draw_text_centered(int center_x, int y, const char *text, int scale, uint16_t fg, uint16_t bg)
{
    draw_text(center_x - text_width(text, scale) / 2, y, text, scale, fg, bg);
}

static void draw_frame(void)
{
    char bpm_line[16];
    char detail_line[32];
    char metrics_line[32];
    uint16_t state_color = COLOR_MUTED;

    fill_rect(0, 0, BOARD_LCD_WIDTH, BOARD_LCD_HEIGHT, COLOR_BACKGROUND);
    fill_rect(10, 10, BOARD_LCD_WIDTH - 20, BOARD_LCD_HEIGHT - 20, COLOR_PANEL);
    fill_rect(20, 48, BOARD_LCD_WIDTH - 40, 2, COLOR_DIVIDER);
    fill_rect(20, 232, BOARD_LCD_WIDTH - 40, 2, COLOR_DIVIDER);

    draw_text_centered(BOARD_LCD_WIDTH / 2, 24, "TEMPO DETECT", 2, COLOR_TEXT, COLOR_PANEL);

    if (s_has_output) {
        snprintf(bpm_line, sizeof(bpm_line), "%3d BPM", s_bpm);
        draw_text_centered(BOARD_LCD_WIDTH / 2, 90, bpm_line, 4, COLOR_ACCENT, COLOR_PANEL);
    } else {
        draw_text_centered(BOARD_LCD_WIDTH / 2, 98, "SEARCHING...", 3, COLOR_ACCENT, COLOR_PANEL);
    }

    if (strcmp(s_state_label, "LOCKED") == 0) {
        state_color = COLOR_GOOD;
    } else if (strcmp(s_state_label, "CANDIDATE") == 0) {
        state_color = COLOR_WARN;
    }

    snprintf(detail_line, sizeof(detail_line), "%s %2d%% CONF", s_state_label, s_confidence);
    draw_text_centered(BOARD_LCD_WIDTH / 2, 164, detail_line, 2, state_color, COLOR_PANEL);

    if (!s_has_output) {
        draw_text_centered(BOARD_LCD_WIDTH / 2, 192, "LISTENING FOR BEAT", 1, COLOR_MUTED, COLOR_PANEL);
    }

    snprintf(metrics_line, sizeof(metrics_line), "IN:%2d%% NOISE:%2d%%", s_input_level, s_noise_level);
    draw_text_centered(BOARD_LCD_WIDTH / 2, 244, metrics_line, 2, COLOR_TEXT, COLOR_PANEL);
    draw_text_centered(BOARD_LCD_WIDTH / 2, 280, "[HALF] [DBL] [RESET]", 1, COLOR_MUTED, COLOR_PANEL);
}

static void flush_framebuffer(void)
{
    if (!s_display_ready) {
        return;
    }

    lcd_set_address_window(0, 0, BOARD_LCD_WIDTH - 1, BOARD_LCD_HEIGHT - 1);

    for (int y = 0; y < BOARD_LCD_HEIGHT; ++y) {
        const uint16_t *src = &s_framebuffer[y * BOARD_LCD_WIDTH];
        for (int x = 0; x < BOARD_LCD_WIDTH; ++x) {
            uint16_t color = src[x];
            s_scanline[x] = (uint16_t)((color << 8) | (color >> 8));
        }
        lcd_data(s_scanline, sizeof(s_scanline));
    }
}

void display_init(void)
{
    esp_err_t err;

    gpio_config_t output_pins = {
        .mode = GPIO_MODE_OUTPUT,
        .pin_bit_mask = (1ULL << BOARD_LCD_PIN_DC) | (1ULL << BOARD_LCD_PIN_BACKLIGHT),
    };
    ESP_ERROR_CHECK(gpio_config(&output_pins));
    gpio_set_level(BOARD_LCD_PIN_BACKLIGHT, 0);

    spi_bus_config_t bus_config = {
        .sclk_io_num = BOARD_LCD_PIN_SCK,
        .mosi_io_num = BOARD_LCD_PIN_MOSI,
        .miso_io_num = BOARD_LCD_PIN_MISO,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = BOARD_LCD_WIDTH * sizeof(uint16_t),
    };
    err = spi_bus_initialize(BOARD_LCD_SPI_HOST, &bus_config, SPI_DMA_CH_AUTO);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_ERROR_CHECK(err);
    }

    spi_device_interface_config_t dev_config = {
        .clock_speed_hz = BOARD_LCD_PIXEL_CLOCK_HZ,
        .mode = 0,
        .spics_io_num = BOARD_LCD_PIN_CS,
        .queue_size = 1,
    };
    ESP_ERROR_CHECK(spi_bus_add_device(BOARD_LCD_SPI_HOST, &dev_config, &s_lcd_spi));

    lcd_init_panel();
    gpio_set_level(BOARD_LCD_PIN_BACKLIGHT, 1);

    s_state_label = "SEARCHING";
    s_bpm = 0;
    s_confidence = 0;
    s_input_level = 0;
    s_noise_level = 0;
    s_has_output = false;
    s_display_ready = true;

    draw_frame();
    flush_framebuffer();
    ESP_LOGI(DISPLAY_TAG, "ILI9341 display initialized");
}

void display_update_status(const tempo_output_t *output)
{
    if (!output || !s_display_ready) {
        return;
    }

    s_has_output = output->bpm > 0;
    s_bpm = output->bpm;
    s_confidence = output->confidence;
    s_input_level = output->input_level;
    s_noise_level = output->noise_level;

    switch (output->state) {
    case TEMPO_STATE_LOCKED:
        s_state_label = "LOCKED";
        break;
    case TEMPO_STATE_CANDIDATE:
        s_state_label = "CANDIDATE";
        break;
    case TEMPO_STATE_NO_TEMPO:
        s_state_label = "NO TEMPO";
        s_has_output = false;
        break;
    case TEMPO_STATE_SEARCHING:
    default:
        s_state_label = "SEARCHING";
        s_has_output = false;
        break;
    }

    draw_frame();
    flush_framebuffer();
}
