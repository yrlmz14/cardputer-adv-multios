#include "hal_adv.h"
#include "font6x8.h"
#include "font4x8.h"

#include <string.h>
#include <stdio.h>
#include <stdlib.h>

/* ============================================================================
 * Shared Exclusive-Ownership Static SRAM Arena (zero dynamic malloc)
 * ============================================================================ */
uint8_t g_shared_arena[ADV_SHARED_ARENA_SIZE]     __attribute__((aligned(16)));
uint8_t g_shared_scratch[ADV_SHARED_SCRATCH_SIZE] __attribute__((aligned(16)));

static adv_display_cfg_t g_disp_cfg = {
    .cs_pin      = PIN_EXT_LCD_CS_DEF,
    .dc_pin      = PIN_EXT_LCD_DC_DEF,
    .rst_pin     = PIN_EXT_LCD_RST_DEF,
    .bl_pin      = PIN_EXT_LCD_BL_DEF,
    .rotation    = 1,
    .spi_mhz     = 20,
    .invert      = false,
    .ext_enabled = true,
};

/* 53x30 text-cell terminal buffer: 53*30*2 = 3180 bytes in .bss */
static char     s_term_chars[ADV_TERM_ROWS][ADV_TERM_COLS];
static uint32_t s_dirty_rows = 0x3FFFFFFFu; /* 30 rows */
static int      s_cursor_x = 0;
static int      s_cursor_y = 0;
static uint16_t s_term_fg = ADV_COL_GREEN;
static uint16_t s_term_bg = ADV_COL_BLACK;

static volatile bool s_hotkey_menu = false;
static volatile bool s_hotkey_jev  = false;

static inline uint16_t bswap16(uint16_t v)
{
    return (uint16_t)((v >> 8) | (v << 8));
}

/* ============================================================================
 * ESP32-S3 Hardware Implementation (Cardputer ADV + Waveshare 2.4" ILI9341)
 * ============================================================================ */
#ifdef ESP_PLATFORM

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/stream_buffer.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "driver/i2c_master.h"
#include "driver/uart.h"
#include "driver/sdspi_host.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"
#include "esp_timer.h"
#include "esp_random.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "wear_levelling.h"

static const char *TAG = "hal_adv";

/* ILI9341 / ST7789 common commands */
#define CMD_SWRESET  0x01
#define CMD_SLPOUT   0x11
#define CMD_INVOFF   0x20
#define CMD_INVON    0x21
#define CMD_DISPON   0x29
#define CMD_CASET    0x2A
#define CMD_RASET    0x2B
#define CMD_RAMWR    0x2C
#define CMD_MADCTL   0x36
#define CMD_COLMOD   0x3A

/* Built-in ST7789V2 240x135 landscape offsets */
#define HUD_X_OFFSET 40
#define HUD_Y_OFFSET 53

/* Ping-pong 1-line DMA scanline buffers (zero full-screen framebuffer!) */
DMA_ATTR static uint16_t s_ext_scanline[2][ADV_LCD_W];
static int s_ext_buf_idx = 0;

DMA_ATTR static uint16_t s_hud_scanline[2][ADV_HUD_W];
static int s_hud_buf_idx = 0;

static spi_device_handle_t s_ext_spi = NULL;  /* Waveshare 2.4" ILI9341 on SPI3 */
static spi_device_handle_t s_hud_spi = NULL;  /* Built-in ST7789V2 on SPI2 */
static i2c_master_bus_handle_t s_i2c_bus = NULL;
static i2c_master_dev_handle_t s_kbd_i2c = NULL;
static sdmmc_card_t *s_sd_card = NULL;
static bool s_sd_mounted = false;
static bool s_spi3_inited = false;
static wl_handle_t s_flash_wl = WL_INVALID_HANDLE;
static bool s_flash_mounted = false;

extern void hal_periph_load_display_cfg_nvs(void);
extern void hal_periph_init(void);
i2c_master_bus_handle_t hal_adv_get_i2c_bus(void) { return s_i2c_bus; }
adv_display_cfg_t *hal_adv_display_cfg_mut(void) { return &g_disp_cfg; }

/* Static FreeRTOS StreamBuffer & task stack for keyboard/UART input */
#define KBD_STREAM_SIZE 256
static uint8_t s_kbd_storage[KBD_STREAM_SIZE + 1];
static StaticStreamBuffer_t s_kbd_struct;
static StreamBufferHandle_t s_kbd_stream = NULL;

#define KBD_TASK_STACK_WORDS 2048
static StackType_t  s_kbd_stack[KBD_TASK_STACK_WORDS];
static StaticTask_t s_kbd_tcb;

static void spi_send_cmd(spi_device_handle_t dev, int dc_pin, uint8_t cmd)
{
    if (!dev) return;
    spi_transaction_t t = {
        .length = 8,
        .tx_buffer = &cmd,
    };
    gpio_set_level(dc_pin, 0);
    spi_device_polling_transmit(dev, &t);
}

static void spi_send_data(spi_device_handle_t dev, int dc_pin, const void *data, size_t len)
{
    if (!dev || len == 0) return;
    spi_transaction_t t = {
        .length = len * 8,
        .tx_buffer = data,
    };
    gpio_set_level(dc_pin, 1);
    spi_device_polling_transmit(dev, &t);
}

static void ext_set_window(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1)
{
    if (!s_ext_spi) return;
    uint8_t caset[4] = { (uint8_t)(x0 >> 8), (uint8_t)(x0 & 0xFF),
                         (uint8_t)(x1 >> 8), (uint8_t)(x1 & 0xFF) };
    uint8_t raset[4] = { (uint8_t)(y0 >> 8), (uint8_t)(y0 & 0xFF),
                         (uint8_t)(y1 >> 8), (uint8_t)(y1 & 0xFF) };
    spi_device_acquire_bus(s_ext_spi, portMAX_DELAY);
    spi_send_cmd(s_ext_spi, g_disp_cfg.dc_pin, CMD_CASET);
    spi_send_data(s_ext_spi, g_disp_cfg.dc_pin, caset, 4);
    spi_send_cmd(s_ext_spi, g_disp_cfg.dc_pin, CMD_RASET);
    spi_send_data(s_ext_spi, g_disp_cfg.dc_pin, raset, 4);
    spi_send_cmd(s_ext_spi, g_disp_cfg.dc_pin, CMD_RAMWR);
    spi_device_release_bus(s_ext_spi);
}

static void hud_set_window(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1)
{
    if (!s_hud_spi) return;
    uint16_t xs = x0 + HUD_X_OFFSET, xe = x1 + HUD_X_OFFSET;
    uint16_t ys = y0 + HUD_Y_OFFSET, ye = y1 + HUD_Y_OFFSET;
    uint8_t caset[4] = { (uint8_t)(xs >> 8), (uint8_t)(xs & 0xFF),
                         (uint8_t)(xe >> 8), (uint8_t)(xe & 0xFF) };
    uint8_t raset[4] = { (uint8_t)(ys >> 8), (uint8_t)(ys & 0xFF),
                         (uint8_t)(ye >> 8), (uint8_t)(ye & 0xFF) };
    spi_send_cmd(s_hud_spi, PIN_INT_LCD_DC, CMD_CASET);
    spi_send_data(s_hud_spi, PIN_INT_LCD_DC, caset, 4);
    spi_send_cmd(s_hud_spi, PIN_INT_LCD_DC, CMD_RASET);
    spi_send_data(s_hud_spi, PIN_INT_LCD_DC, raset, 4);
    spi_send_cmd(s_hud_spi, PIN_INT_LCD_DC, CMD_RAMWR);
}

static void load_display_cfg_from_sd(void)
{
    FILE *fp = fopen("/sd/display.cfg", "r");
    if (!fp) return;
    char line[96];
    while (fgets(line, sizeof(line), fp)) {
        char key[32];
        int val = 0;
        if (sscanf(line, " %31[^= ] = %d", key, &val) == 2) {
            if (strcmp(key, "cs") == 0)          g_disp_cfg.cs_pin = val;
            else if (strcmp(key, "dc") == 0)     g_disp_cfg.dc_pin = val;
            else if (strcmp(key, "rst") == 0)    g_disp_cfg.rst_pin = val;
            else if (strcmp(key, "bl") == 0)     g_disp_cfg.bl_pin = val;
            else if (strcmp(key, "rotation") == 0) g_disp_cfg.rotation = val & 3;
            else if (strcmp(key, "spi_mhz") == 0 && val >= 4 && val <= 60) g_disp_cfg.spi_mhz = val;
            else if (strcmp(key, "invert") == 0) g_disp_cfg.invert = (val != 0);
            else if (strcmp(key, "ext") == 0)    g_disp_cfg.ext_enabled = (val != 0);
        }
    }
    fclose(fp);
    ESP_LOGI(TAG, "Loaded /sd/display.cfg: CS=%d DC=%d RST=%d BL=%d rot=%d %dMHz",
             g_disp_cfg.cs_pin, g_disp_cfg.dc_pin, g_disp_cfg.rst_pin,
             g_disp_cfg.bl_pin, g_disp_cfg.rotation, g_disp_cfg.spi_mhz);
}

static void init_spi3_and_sd(void)
{
    /* Initialize SPI3 ONCE; both microSD (CS=12) and Waveshare 2.4" ILI9341 share it */
    spi_bus_config_t bus_cfg = {
        .mosi_io_num = PIN_SPI3_MOSI,
        .miso_io_num = PIN_SPI3_MISO,
        .sclk_io_num = PIN_SPI3_SCLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 4096,
    };
    if (spi_bus_initialize(SPI3_HOST, &bus_cfg, SPI_DMA_CH_AUTO) == ESP_OK) {
        s_spi3_inited = true;
    } else {
        ESP_LOGW(TAG, "SPI3 init failed");
        return;
    }

    /* Try mounting microSD on SPI3 (optional; gracefully skipped in QEMU) */
    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = SPI3_HOST;
    sdspi_device_config_t slot_cfg = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot_cfg.gpio_cs = PIN_SD_CS;
    slot_cfg.host_id = SPI3_HOST;

    esp_vfs_fat_sdmmc_mount_config_t mount_cfg = {
        .format_if_mount_failed = false,
        .max_files = 4,
        .allocation_unit_size = 16 * 1024,
    };
    if (esp_vfs_fat_sdspi_mount("/sd", &host, &slot_cfg, &mount_cfg, &s_sd_card) == ESP_OK) {
        s_sd_mounted = true;
        ESP_LOGI(TAG, "microSD mounted at /sd");
        load_display_cfg_from_sd();
    } else {
        ESP_LOGW(TAG, "microSD not detected (using Flash/embedded fallback)");
    }
}

static void init_ext_ili9341(void)
{
    if (!s_spi3_inited || !g_disp_cfg.ext_enabled) return;

    uint64_t mask = (1ULL << g_disp_cfg.dc_pin);
    if (g_disp_cfg.rst_pin >= 0) mask |= (1ULL << g_disp_cfg.rst_pin);
    if (g_disp_cfg.bl_pin >= 0)  mask |= (1ULL << g_disp_cfg.bl_pin);

    gpio_config_t io = {
        .pin_bit_mask = mask,
        .mode = GPIO_MODE_OUTPUT,
    };
    gpio_config(&io);
    if (g_disp_cfg.bl_pin >= 0) gpio_set_level(g_disp_cfg.bl_pin, 0);

    if (g_disp_cfg.rst_pin >= 0) {
        gpio_set_level(g_disp_cfg.rst_pin, 0);
        vTaskDelay(pdMS_TO_TICKS(20));
        gpio_set_level(g_disp_cfg.rst_pin, 1);
        vTaskDelay(pdMS_TO_TICKS(120));
    }

    spi_device_interface_config_t devcfg = {
        .clock_speed_hz = g_disp_cfg.spi_mhz * 1000 * 1000,
        .mode = 0,
        .spics_io_num = g_disp_cfg.cs_pin,
        .queue_size = 2,
    };
    if (spi_bus_add_device(SPI3_HOST, &devcfg, &s_ext_spi) != ESP_OK) {
        ESP_LOGW(TAG, "Failed to attach ILI9341 on SPI3");
        return;
    }

    /* Full Waveshare 2.4" ILI9341 init sequence (Power, VCOM, Frame Rate, Display Ctrl) */
    spi_device_acquire_bus(s_ext_spi, portMAX_DELAY);
    spi_send_cmd(s_ext_spi, g_disp_cfg.dc_pin, CMD_SWRESET);
    spi_device_release_bus(s_ext_spi);
    vTaskDelay(pdMS_TO_TICKS(120));

    static const struct { uint8_t cmd; uint8_t len; uint8_t data[15]; } ili_init[] = {
        { 0xCF, 3,  { 0x00, 0xC1, 0x30 } },
        { 0xED, 4,  { 0x64, 0x03, 0x12, 0x81 } },
        { 0xE8, 3,  { 0x85, 0x00, 0x78 } },
        { 0xCB, 5,  { 0x39, 0x2C, 0x00, 0x34, 0x02 } },
        { 0xF7, 1,  { 0x20 } },
        { 0xEA, 2,  { 0x00, 0x00 } },
        { 0xC0, 1,  { 0x23 } },             /* Power control VRH[5:0] */
        { 0xC1, 1,  { 0x10 } },             /* Power control SAP[2:0];BT[3:0] */
        { 0xC5, 2,  { 0x3E, 0x28 } },       /* VCOM control 1 */
        { 0xC7, 1,  { 0x86 } },             /* VCOM control 2 */
        { 0xB1, 2,  { 0x00, 0x18 } },       /* Frame Rate Control (79 Hz) */
        { 0xB6, 3,  { 0x08, 0x82, 0x27 } }, /* Display Function Control */
        { 0xF2, 1,  { 0x00 } },             /* 3Gamma Disable */
        { 0x26, 1,  { 0x01 } },             /* Gamma curve selected */
    };

    spi_device_acquire_bus(s_ext_spi, portMAX_DELAY);
    for (size_t i = 0; i < sizeof(ili_init) / sizeof(ili_init[0]); i++) {
        spi_send_cmd(s_ext_spi, g_disp_cfg.dc_pin, ili_init[i].cmd);
        spi_send_data(s_ext_spi, g_disp_cfg.dc_pin, ili_init[i].data, ili_init[i].len);
    }
    static const uint8_t madctl_lut[4] = { 0x48, 0x28, 0x88, 0xE8 }; /* BGR order for ILI9341 */
    uint8_t colmod = 0x55; /* 16-bit RGB565 */
    uint8_t madctl = madctl_lut[g_disp_cfg.rotation & 3];
    spi_send_cmd(s_ext_spi, g_disp_cfg.dc_pin, CMD_COLMOD);
    spi_send_data(s_ext_spi, g_disp_cfg.dc_pin, &colmod, 1);
    spi_send_cmd(s_ext_spi, g_disp_cfg.dc_pin, CMD_MADCTL);
    spi_send_data(s_ext_spi, g_disp_cfg.dc_pin, &madctl, 1);
    spi_send_cmd(s_ext_spi, g_disp_cfg.dc_pin, g_disp_cfg.invert ? CMD_INVON : CMD_INVOFF);
    spi_send_cmd(s_ext_spi, g_disp_cfg.dc_pin, CMD_SLPOUT);
    spi_device_release_bus(s_ext_spi);
    vTaskDelay(pdMS_TO_TICKS(120));

    spi_device_acquire_bus(s_ext_spi, portMAX_DELAY);
    spi_send_cmd(s_ext_spi, g_disp_cfg.dc_pin, CMD_DISPON);
    spi_device_release_bus(s_ext_spi);
    vTaskDelay(pdMS_TO_TICKS(20));

    if (g_disp_cfg.bl_pin >= 0) gpio_set_level(g_disp_cfg.bl_pin, 1);
    ESP_LOGI(TAG, "Waveshare 2.4\" ILI9341 (320x240 @ %dMHz) ready on SPI3 CS=%d DC=%d RST=%d",
             g_disp_cfg.spi_mhz, g_disp_cfg.cs_pin, g_disp_cfg.dc_pin, g_disp_cfg.rst_pin);
}

static void init_hud_st7789(void)
{
    gpio_config_t io = {
        .pin_bit_mask = (1ULL << PIN_INT_LCD_DC) | (1ULL << PIN_INT_LCD_RST) | (1ULL << PIN_INT_LCD_BL),
        .mode = GPIO_MODE_OUTPUT,
    };
    gpio_config(&io);
    gpio_set_level(PIN_INT_LCD_BL, 0);

    gpio_set_level(PIN_INT_LCD_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level(PIN_INT_LCD_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(100));

    spi_bus_config_t buscfg = {
        .mosi_io_num = PIN_INT_LCD_MOSI,
        .miso_io_num = -1,
        .sclk_io_num = PIN_INT_LCD_SCLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = ADV_HUD_W * 2 + 8,
    };
    if (spi_bus_initialize(SPI2_HOST, &buscfg, SPI_DMA_CH_AUTO) != ESP_OK) return;

    spi_device_interface_config_t devcfg = {
        .clock_speed_hz = 40 * 1000 * 1000,
        .mode = 0,
        .spics_io_num = PIN_INT_LCD_CS,
        .queue_size = 2,
    };
    if (spi_bus_add_device(SPI2_HOST, &devcfg, &s_hud_spi) != ESP_OK) return;

    spi_send_cmd(s_hud_spi, PIN_INT_LCD_DC, CMD_SWRESET);
    vTaskDelay(pdMS_TO_TICKS(100));
    spi_send_cmd(s_hud_spi, PIN_INT_LCD_DC, CMD_SLPOUT);
    vTaskDelay(pdMS_TO_TICKS(100));
    uint8_t colmod = 0x55;
    spi_send_cmd(s_hud_spi, PIN_INT_LCD_DC, CMD_COLMOD);
    spi_send_data(s_hud_spi, PIN_INT_LCD_DC, &colmod, 1);
    uint8_t madctl = 0x60;
    spi_send_cmd(s_hud_spi, PIN_INT_LCD_DC, CMD_MADCTL);
    spi_send_data(s_hud_spi, PIN_INT_LCD_DC, &madctl, 1);
    spi_send_cmd(s_hud_spi, PIN_INT_LCD_DC, CMD_INVON);
    spi_send_cmd(s_hud_spi, PIN_INT_LCD_DC, CMD_DISPON);
    vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level(PIN_INT_LCD_BL, 1);
}

void hal_disp_blit_scanline(uint16_t y, const uint16_t *rgb565_320)
{
    if (y >= ADV_LCD_H || !rgb565_320 || !s_ext_spi) return;
    uint16_t *dma = s_ext_scanline[s_ext_buf_idx];
    s_ext_buf_idx ^= 1;
    for (int x = 0; x < ADV_LCD_W; x++) {
        dma[x] = bswap16(rgb565_320[x]);
    }
    ext_set_window(0, y, ADV_LCD_W - 1, y);
    spi_device_acquire_bus(s_ext_spi, portMAX_DELAY);
    spi_send_data(s_ext_spi, g_disp_cfg.dc_pin, dma, ADV_LCD_W * 2);
    spi_device_release_bus(s_ext_spi);
}

void hal_disp_fill_rect(int x, int y, int w, int h, uint16_t rgb565)
{
    if (!s_ext_spi || w <= 0 || h <= 0) return;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > ADV_LCD_W) w = ADV_LCD_W - x;
    if (y + h > ADV_LCD_H) h = ADV_LCD_H - y;
    if (w <= 0 || h <= 0) return;

    uint16_t *dma = s_ext_scanline[s_ext_buf_idx];
    s_ext_buf_idx ^= 1;
    uint16_t be = bswap16(rgb565);
    for (int i = 0; i < w; i++) dma[i] = be;

    ext_set_window((uint16_t)x, (uint16_t)y, (uint16_t)(x + w - 1), (uint16_t)(y + h - 1));
    spi_device_acquire_bus(s_ext_spi, portMAX_DELAY);
    for (int row = 0; row < h; row++) {
        spi_send_data(s_ext_spi, g_disp_cfg.dc_pin, dma, (size_t)w * 2);
    }
    spi_device_release_bus(s_ext_spi);
}

void hal_disp_draw_pixel(int x, int y, uint16_t rgb565)
{
    hal_disp_fill_rect(x, y, 1, 1, rgb565);
}

void hal_disp_clear(uint16_t rgb565)
{
    hal_disp_fill_rect(0, 0, ADV_LCD_W, ADV_LCD_H, rgb565);
}

void hal_disp_draw_text(int x, int y, const char *str, uint16_t fg, uint16_t bg)
{
    if (!s_ext_spi || !str) return;
    int len = (int)strlen(str);
    int max_chars = (ADV_LCD_W - x) / 6;
    if (len > max_chars) len = max_chars;
    if (len <= 0 || y < 0 || y + 8 > ADV_LCD_H) return;

    uint16_t fg_be = bswap16(fg);
    uint16_t bg_be = bswap16(bg);
    ext_set_window((uint16_t)x, (uint16_t)y, (uint16_t)(x + len * 6 - 1), (uint16_t)(y + 7));
    spi_device_acquire_bus(s_ext_spi, portMAX_DELAY);
    for (int py = 0; py < 8; py++) {
        uint16_t *line = s_ext_scanline[s_ext_buf_idx];
        s_ext_buf_idx ^= 1;
        uint8_t bit = (uint8_t)(1u << py);
        for (int c = 0; c < len; c++) {
            uint8_t ch = (uint8_t)str[c];
            const uint8_t *glyph = (ch >= 0x20 && ch <= 0x7E) ? font6x8_data[ch - 0x20] : font6x8_data[0];
            int bx = c * 6;
            for (int px = 0; px < 6; px++) {
                line[bx + px] = (glyph[px] & bit) ? fg_be : bg_be;
            }
        }
        spi_send_data(s_ext_spi, g_disp_cfg.dc_pin, line, (size_t)(len * 6) * 2);
    }
    spi_device_release_bus(s_ext_spi);
}

void hal_disp_draw_text_4x8(int x, int y, const char *str, uint16_t fg, uint16_t bg)
{
    if (!s_ext_spi || !str) return;
    int len = (int)strlen(str);
    int max_chars = (ADV_LCD_W - x) / 4;
    if (len > max_chars) len = max_chars;
    if (len <= 0 || y < 0 || y + 8 > ADV_LCD_H) return;

    uint16_t fg_be = bswap16(fg);
    uint16_t bg_be = bswap16(bg);
    ext_set_window((uint16_t)x, (uint16_t)y, (uint16_t)(x + len * 4 - 1), (uint16_t)(y + 7));
    spi_device_acquire_bus(s_ext_spi, portMAX_DELAY);
    for (int py = 0; py < 8; py++) {
        uint16_t *line = s_ext_scanline[s_ext_buf_idx];
        s_ext_buf_idx ^= 1;
        for (int c = 0; c < len; c++) {
            uint8_t ch = (uint8_t)str[c];
            uint8_t bits = gb_sdl_font_4x8[ch * 8 + py];
            int bx = c * 4;
            line[bx + 0] = (bits & 0x80) ? fg_be : bg_be;
            line[bx + 1] = (bits & 0x40) ? fg_be : bg_be;
            line[bx + 2] = (bits & 0x20) ? fg_be : bg_be;
            line[bx + 3] = (bits & 0x10) ? fg_be : bg_be;
        }
        spi_send_data(s_ext_spi, g_disp_cfg.dc_pin, line, (size_t)(len * 4) * 2);
    }
    spi_device_release_bus(s_ext_spi);
}

void hal_hud_fill_rect(int x, int y, int w, int h, uint16_t rgb565)
{
    if (!s_hud_spi || w <= 0 || h <= 0) return;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > ADV_HUD_W) w = ADV_HUD_W - x;
    if (y + h > ADV_HUD_H) h = ADV_HUD_H - y;
    if (w <= 0 || h <= 0) return;

    uint16_t *line = s_hud_scanline[s_hud_buf_idx];
    s_hud_buf_idx ^= 1;
    uint16_t be = bswap16(rgb565);
    for (int i = 0; i < w; i++) line[i] = be;
    hud_set_window((uint16_t)x, (uint16_t)y, (uint16_t)(x + w - 1), (uint16_t)(y + h - 1));
    for (int row = 0; row < h; row++) {
        spi_send_data(s_hud_spi, PIN_INT_LCD_DC, line, (size_t)w * 2);
    }
}

void hal_hud_clear(uint16_t rgb565)
{
    hal_hud_fill_rect(0, 0, ADV_HUD_W, ADV_HUD_H, rgb565);
}

void hal_hud_draw_text(int x, int y, const char *str, uint16_t fg, uint16_t bg)
{
    if (!s_hud_spi || !str) return;
    int len = (int)strlen(str);
    int max_chars = (ADV_HUD_W - x) / 6;
    if (len > max_chars) len = max_chars;
    if (len <= 0 || y < 0 || y + 8 > ADV_HUD_H) return;

    uint16_t fg_be = bswap16(fg);
    uint16_t bg_be = bswap16(bg);
    hud_set_window((uint16_t)x, (uint16_t)y, (uint16_t)(x + len * 6 - 1), (uint16_t)(y + 7));
    for (int py = 0; py < 8; py++) {
        uint16_t *line = s_hud_scanline[s_hud_buf_idx];
        s_hud_buf_idx ^= 1;
        uint8_t bit = (uint8_t)(1u << py);
        for (int c = 0; c < len; c++) {
            uint8_t ch = (uint8_t)str[c];
            const uint8_t *glyph = (ch >= 0x20 && ch <= 0x7E) ? font6x8_data[ch - 0x20] : font6x8_data[0];
            int bx = c * 6;
            for (int px = 0; px < 6; px++) {
                line[bx + px] = (glyph[px] & bit) ? fg_be : bg_be;
            }
        }
        spi_send_data(s_hud_spi, PIN_INT_LCD_DC, line, (size_t)(len * 6) * 2);
    }
}

void hal_hud_status(const char *os_name, const char *line1, const char *line2, const char *line3)
{
    if (!s_hud_spi) return;
    hal_hud_clear(ADV_COL_NAVY);

    char hdr[40];
    snprintf(hdr, sizeof(hdr), "ADV MultiOS | %-22s", os_name ? os_name : "Menu");
    hal_hud_draw_text(4, 6, hdr, ADV_COL_YELLOW, ADV_COL_NAVY);

    int bat = hal_battery_percent();
    char mem[40];
    if (bat >= 0) {
        snprintf(mem, sizeof(mem), "RAM:%uK SD:%s Bat:%d%%",
                 (unsigned)(hal_adv_free_sram() / 1024), s_sd_mounted ? "OK" : "--", bat);
    } else {
        snprintf(mem, sizeof(mem), "RAM:%uK SD:%s Bat:USB",
                 (unsigned)(hal_adv_free_sram() / 1024), s_sd_mounted ? "OK" : "--");
    }
    hal_hud_draw_text(4, 22, mem, ADV_COL_CYAN, ADV_COL_NAVY);

    if (line1) hal_hud_draw_text(4, 46, line1, ADV_COL_WHITE, ADV_COL_NAVY);
    if (line2) hal_hud_draw_text(4, 64, line2, ADV_COL_GREEN, ADV_COL_NAVY);
    if (line3) hal_hud_draw_text(4, 82, line3, ADV_COL_GRAY,  ADV_COL_NAVY);
    hal_hud_draw_text(4, 114, "Fn+J: Jev AI | Fn+Esc: Menu", ADV_COL_YELLOW, ADV_COL_NAVY);
}

/* ============================================================================
 * TCA8418 I2C Keyboard + UART0 Serial Mirror (works on hardware AND QEMU!)
 * ============================================================================ */
#define TCA_REG_CFG         0x01
#define TCA_REG_INT_STAT    0x02
#define TCA_REG_KEY_LCK_EC  0x03
#define TCA_REG_KEY_EVENT_A 0x04
#define TCA_REG_KP_GPIO1    0x1D
#define TCA_REG_KP_GPIO2    0x1E
#define TCA_REG_KP_GPIO3    0x1F

static const char keymap_normal[4][14] = {
    { '`', '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=', '\b' },
    { '\t','q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']', '\\' },
    { 0,   0,   'a', 's', 'd', 'f', 'g', 'h', 'j', 'k', 'l', ';', '\'','\n' },
    { 0,   0,   0,   'z', 'x', 'c', 'v', 'b', 'n', 'm', ',', '.', '/', ' '  },
};

static const char keymap_shift[4][14] = {
    { '~', '!', '@', '#', '$', '%', '^', '&', '*', '(', ')', '_', '+', '\b' },
    { '\t','Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', '{', '}', '|'  },
    { 0,   0,   'A', 'S', 'D', 'F', 'G', 'H', 'J', 'K', 'L', ':', '"', '\n' },
    { 0,   0,   0,   'Z', 'X', 'C', 'V', 'B', 'N', 'M', '<', '>', '?', ' '  },
};

static esp_err_t tca_write_reg(uint8_t reg, uint8_t val)
{
    uint8_t buf[2] = { reg, val };
    return i2c_master_transmit(s_kbd_i2c, buf, 2, 20);
}

static esp_err_t tca_read_reg(uint8_t reg, uint8_t *val)
{
    return i2c_master_transmit_receive(s_kbd_i2c, &reg, 1, val, 1, 20);
}

static int      s_brt_pct = 85;
static bool     s_brt_pwm_ready = false;
static bool     s_auto_dimmed = false;
static uint64_t s_last_activity_us = 0;

static void apply_backlight_pct(int pct)
{
    if (pct < 5) pct = 5;
    if (pct > 100) pct = 100;
    if (!s_brt_pwm_ready) return;
    uint32_t duty = (uint32_t)((pct * 255) / 100);
    if (g_disp_cfg.bl_pin >= 0) {
        ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, duty);
        ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
    }
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1, duty);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1);
}

static void init_backlight_pwm(void)
{
    nvs_handle_t h;
    if (nvs_open("adv_disp", NVS_READONLY, &h) == ESP_OK) {
        int32_t v = 85;
        if (nvs_get_i32(h, "brt", &v) == ESP_OK && v >= 10 && v <= 100) {
            s_brt_pct = (int)v;
        }
        nvs_close(h);
    }
    ledc_timer_config_t tcfg = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = LEDC_TIMER_8_BIT,
        .timer_num = LEDC_TIMER_0,
        .freq_hz = 5000,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    if (ledc_timer_config(&tcfg) == ESP_OK) {
        if (g_disp_cfg.bl_pin >= 0) {
            ledc_channel_config_t ch0 = {
                .gpio_num = g_disp_cfg.bl_pin,
                .speed_mode = LEDC_LOW_SPEED_MODE,
                .channel = LEDC_CHANNEL_0,
                .timer_sel = LEDC_TIMER_0,
                .duty = (uint32_t)((s_brt_pct * 255) / 100),
                .hpoint = 0,
            };
            ledc_channel_config(&ch0);
        }
        ledc_channel_config_t ch1 = {
            .gpio_num = PIN_INT_LCD_BL,
            .speed_mode = LEDC_LOW_SPEED_MODE,
            .channel = LEDC_CHANNEL_1,
            .timer_sel = LEDC_TIMER_0,
            .duty = (uint32_t)((s_brt_pct * 255) / 100),
            .hpoint = 0,
        };
        ledc_channel_config(&ch1);
        s_brt_pwm_ready = true;
    }
    s_last_activity_us = (uint64_t)esp_timer_get_time();
}

void hal_disp_set_brightness(int pct)
{
    if (pct < 10) pct = 10;
    if (pct > 100) pct = 100;
    s_brt_pct = pct;
    s_auto_dimmed = false;
    s_last_activity_us = (uint64_t)esp_timer_get_time();
    apply_backlight_pct(s_brt_pct);
    nvs_handle_t h;
    if (nvs_open("adv_disp", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_i32(h, "brt", (int32_t)s_brt_pct);
        nvs_commit(h);
        nvs_close(h);
    }
}

int hal_disp_get_brightness(void) { return s_brt_pct; }

void hal_disp_activity_poke(void)
{
    s_last_activity_us = (uint64_t)esp_timer_get_time();
    if (s_auto_dimmed) {
        s_auto_dimmed = false;
        apply_backlight_pct(s_brt_pct);
    }
}

static void push_input_byte(uint8_t ch)
{
    hal_disp_activity_poke();
    if (ch == ADV_KEY_HOTKEY_BRTDN || ch == ADV_KEY_HOTKEY_BRTUP) {
        int next = s_brt_pct + ((ch == ADV_KEY_HOTKEY_BRTUP) ? 15 : -15);
        hal_disp_set_brightness(next);
        char bb[32];
        snprintf(bb, sizeof(bb), "Backlight: %d%%", s_brt_pct);
        hal_hud_status("Brightness", bb, "Saved to NVS", "Fn+-: Dim | Fn+=: Bright");
        return;
    }
    if (ch == ADV_KEY_HOTKEY_MENU) {
        s_hotkey_menu = true;
    } else if (ch == ADV_KEY_HOTKEY_JEV) {
        s_hotkey_jev = true;
    }
    if (s_kbd_stream) {
        xStreamBufferSend(s_kbd_stream, &ch, 1, 0);
    }
}

static void kbd_poll_task(void *arg)
{
    (void)arg;
    bool mod_shift = false, mod_ctrl = false, mod_fn = false;
    uint32_t dim_check_ticks = 0;

    for (;;) {
        /* 1. Poll TCA8418 I2C keyboard on real Cardputer ADV */
        uint8_t ec = 0;
        if (s_kbd_i2c && tca_read_reg(TCA_REG_KEY_LCK_EC, &ec) == ESP_OK) {
            uint8_t count = ec & 0x0Fu;
            while (count-- > 0) {
                uint8_t ev = 0;
                if (tca_read_reg(TCA_REG_KEY_EVENT_A, &ev) != ESP_OK || ev == 0) break;
                bool pressed = (ev & 0x80u) != 0;
                uint8_t code = (ev & 0x7Fu) - 1u;
                int row = code / 10;
                int col = code % 10;
                if (row >= 4 || col >= 14) continue;
                if (row == 2 && col == 0) { mod_fn = pressed; continue; }
                if (row == 2 && col == 1) { mod_shift = pressed; continue; }
                if (row == 3 && col == 0) { mod_ctrl = pressed; continue; }
                if (!pressed) continue;

                uint8_t ch = (uint8_t)(mod_shift ? keymap_shift[row][col] : keymap_normal[row][col]);
                if (ch == 0) continue;

                if (mod_fn && ch == 'j') { push_input_byte(ADV_KEY_HOTKEY_JEV); continue; }
                if (mod_fn && ch == '`') { push_input_byte(ADV_KEY_HOTKEY_MENU); continue; }
                if (mod_fn && ch == 'm') { push_input_byte(ADV_KEY_HOTKEY_MOUSE); continue; }
                if (mod_fn && ch == 't') { push_input_byte(ADV_KEY_HOTKEY_TURBO); continue; }
                if (mod_fn && ch == 'd') { push_input_byte(ADV_KEY_HOTKEY_DISK); continue; }
                if (mod_fn && ch == 's') { push_input_byte(ADV_KEY_HOTKEY_SHOT); continue; }
                if (mod_fn && ch == '5') { push_input_byte(ADV_KEY_HOTKEY_SAVE); continue; }
                if (mod_fn && ch == '9') { push_input_byte(ADV_KEY_HOTKEY_LOAD); continue; }
                if (mod_fn && ch == '[') { push_input_byte(ADV_KEY_HOTKEY_VOLDN); continue; }
                if (mod_fn && ch == ']') { push_input_byte(ADV_KEY_HOTKEY_VOLUP); continue; }
                if (mod_fn && ch == '-') { push_input_byte(ADV_KEY_HOTKEY_BRTDN); continue; }
                if (mod_fn && ch == '=') { push_input_byte(ADV_KEY_HOTKEY_BRTUP); continue; }
                if (mod_fn && ch == ';') { push_input_byte(ADV_KEY_UP); continue; }
                if (mod_fn && ch == '.') { push_input_byte(ADV_KEY_DOWN); continue; }
                if (mod_fn && ch == ',') { push_input_byte(ADV_KEY_LEFT); continue; }
                if (mod_fn && ch == '/') { push_input_byte(ADV_KEY_RIGHT); continue; }
                if (mod_ctrl && ch >= 'a' && ch <= 'z') {
                    ch = (uint8_t)(ch - 'a' + 1);
                }
                push_input_byte(ch);
            }
            tca_write_reg(TCA_REG_INT_STAT, 0xFF);
        }

        /* 2. Poll UART0 non-blocking (enables QEMU ESP32-S3 automated testing!) */
        uint8_t ubuf[16];
        int n = uart_read_bytes(UART_NUM_0, ubuf, sizeof(ubuf), 0);
        for (int i = 0; i < n; i++) {
            uint8_t ch = ubuf[i];
            if (ch == '\r') ch = '\n';
            push_input_byte(ch);
        }

        /* 3. Auto-dim battery saver after 60s of inactivity */
        if (++dim_check_ticks >= 66) {
            dim_check_ticks = 0;
            if (s_brt_pwm_ready && !s_auto_dimmed && s_brt_pct > 15) {
                uint64_t now_us = (uint64_t)esp_timer_get_time();
                if (now_us - s_last_activity_us >= 60000000ULL) {
                    s_auto_dimmed = true;
                    apply_backlight_pct(15);
                }
            }
        }

        vTaskDelay(pdMS_TO_TICKS(15));
    }
}

static void init_kbd_and_uart(void)
{
    s_kbd_stream = xStreamBufferCreateStatic(KBD_STREAM_SIZE, 1, s_kbd_storage, &s_kbd_struct);

    /* Install UART0 RX driver for non-blocking serial input in QEMU & serial monitor */
    uart_driver_install(UART_NUM_0, 256, 0, 0, NULL, 0);

    i2c_master_bus_config_t i2c_cfg = {
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .i2c_port = I2C_NUM_0,
        .scl_io_num = PIN_I2C_SCL,
        .sda_io_num = PIN_I2C_SDA,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    if (i2c_new_master_bus(&i2c_cfg, &s_i2c_bus) == ESP_OK) {
        i2c_device_config_t dev_cfg = {
            .dev_addr_length = I2C_ADDR_BIT_LEN_7,
            .device_address = TCA8418_I2C_ADDR,
            .scl_speed_hz = 400000,
        };
        if (i2c_master_bus_add_device(s_i2c_bus, &dev_cfg, &s_kbd_i2c) == ESP_OK) {
            if (tca_write_reg(TCA_REG_KP_GPIO1, 0x0F) == ESP_OK) {
                tca_write_reg(TCA_REG_KP_GPIO2, 0xFF);
                tca_write_reg(TCA_REG_KP_GPIO3, 0x3F);
                tca_write_reg(TCA_REG_CFG, 0x01);
                tca_write_reg(TCA_REG_INT_STAT, 0xFF);
                ESP_LOGI(TAG, "TCA8418 I2C keyboard ready");
            } else {
                s_kbd_i2c = NULL;
                ESP_LOGW(TAG, "TCA8418 not responding (QEMU/headless mode; using UART0)");
            }
        }
    }

    xTaskCreateStatic(kbd_poll_task, "kbd_poll", KBD_TASK_STACK_WORDS,
                      NULL, 5, s_kbd_stack, &s_kbd_tcb);
}

static void init_flash_disk(void)
{
    esp_vfs_fat_mount_config_t cfg = {
        .max_files = 4,
        .format_if_mount_failed = false,
        .allocation_unit_size = 4096,
    };
    if (esp_vfs_fat_spiflash_mount_rw_wl("/flash", "dos_disk", &cfg, &s_flash_wl) == ESP_OK) {
        s_flash_mounted = true;
        ESP_LOGI(TAG, "Internal dos_disk FAT mounted at /flash");
    } else {
        ESP_LOGI(TAG, "Internal dos_disk not formatted (using SD/embedded)");
    }
}

#include "esp_mac.h"

static bool s_is_qemu = false;
bool hal_adv_is_qemu(void) { return s_is_qemu; }

static bool is_qemu_env(void)
{
    uint8_t mac[6] = {0};
    if (esp_efuse_mac_get_default(mac) != ESP_OK) return false;
    return (mac[0] | mac[1] | mac[2] | mac[3] | mac[4] | mac[5]) == 0;
}

int hal_adv_init(void)
{
    ESP_LOGI(TAG, "Step 1: NVS init");
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }
    hal_periph_load_display_cfg_nvs();

    s_is_qemu = is_qemu_env();
    if (!s_is_qemu) {
        ESP_LOGI(TAG, "Step 2: SPI3 + SD");
        init_spi3_and_sd();
        ESP_LOGI(TAG, "Step 3: External Waveshare 2.4 ILI9341");
        init_ext_ili9341();
        ESP_LOGI(TAG, "Step 4: Internal ST7789V2 HUD");
        init_hud_st7789();
        init_backlight_pwm();
    } else {
        ESP_LOGI(TAG, "QEMU ESP32-S3 detected (zero eFuse MAC): skipping unemulated SPI/I2C DMA");
    }

    ESP_LOGI(TAG, "Step 5: Keyboard + UART0 + Peripherals (Battery/BMI270/ES8311)");
    if (!s_is_qemu) {
        init_kbd_and_uart();
        hal_periph_init();
    } else {
        s_kbd_stream = xStreamBufferCreateStatic(KBD_STREAM_SIZE, 1, s_kbd_storage, &s_kbd_struct);
        uart_driver_install(UART_NUM_0, 256, 0, 0, NULL, 0);
        xTaskCreateStatic(kbd_poll_task, "kbd_poll", KBD_TASK_STACK_WORDS,
                          NULL, 5, s_kbd_stack, &s_kbd_tcb);
    }

    ESP_LOGI(TAG, "Step 6: Flash disk");
    init_flash_disk();

    ESP_LOGI(TAG, "Step 7: Clear display");
    hal_disp_clear(ADV_COL_BLACK);
    hal_term_clear();
    return 0;
}

void hal_adv_deinit(void)
{
    if (s_flash_mounted) {
        esp_vfs_fat_spiflash_unmount_rw_wl("/flash", s_flash_wl);
        s_flash_mounted = false;
    }
    if (s_sd_mounted && s_sd_card) {
        esp_vfs_fat_sdcard_unmount("/sd", s_sd_card);
        s_sd_card = NULL;
        s_sd_mounted = false;
    }
    if (g_disp_cfg.bl_pin >= 0) gpio_set_level(g_disp_cfg.bl_pin, 0);
    gpio_set_level(PIN_INT_LCD_BL, 0);
}

size_t hal_adv_free_sram(void)
{
    return heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

int hal_kbd_read(uint8_t *out, size_t max_len, uint32_t timeout_ms)
{
    if (!s_kbd_stream || max_len == 0) return -1;
    TickType_t ticks = (timeout_ms == 0xFFFFFFFFu) ? portMAX_DELAY : pdMS_TO_TICKS(timeout_ms);
    return (int)xStreamBufferReceive(s_kbd_stream, out, max_len, ticks);
}

void hal_kbd_inject_str(const char *str)
{
    if (!s_kbd_stream || !str) return;
    xStreamBufferSend(s_kbd_stream, str, strlen(str), pdMS_TO_TICKS(50));
}

void hal_clock_gettime(uint64_t *sec, uint32_t *nsec)
{
    int64_t us = esp_timer_get_time();
    *sec = (uint64_t)(us / 1000000LL);
    *nsec = (uint32_t)((us % 1000000LL) * 1000LL);
}

uint64_t hal_time_us(void) { return (uint64_t)esp_timer_get_time(); }
void hal_sleep_ms(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms)); }
void hal_sleep_ns(uint64_t ns) {
    uint32_t ms = (uint32_t)(ns / 1000000ULL);
    if (ms == 0 && ns > 0) ms = 1;
    vTaskDelay(pdMS_TO_TICKS(ms));
}
void hal_get_random(void *buf, size_t len) { esp_fill_random(buf, len); }
bool hal_adv_sd_mounted(void) { return s_sd_mounted; }
bool hal_adv_flash_disk_mounted(void) { return s_flash_mounted; }

#else /* =====================================================================
       * Host Visual Simulator & Unit-Test Backend (320x240 + 240x135 RGB565)
       * ===================================================================== */
#include <time.h>
#include <unistd.h>

static uint16_t s_sim_fb[ADV_LCD_H][ADV_LCD_W];
static uint16_t s_sim_hud[ADV_HUD_H][ADV_HUD_W];
static uint8_t  s_sim_kbd_q[512];
static size_t   s_sim_kbd_r = 0, s_sim_kbd_w = 0;

int  hal_adv_init(void) {
    memset(s_sim_fb, 0, sizeof(s_sim_fb));
    memset(s_sim_hud, 0, sizeof(s_sim_hud));
    hal_term_clear();
    return 0;
}
void hal_adv_deinit(void) {}
size_t hal_adv_free_sram(void) { return 188 * 1024; }
bool hal_adv_sd_mounted(void) { return false; }
bool hal_adv_flash_disk_mounted(void) { return false; }
bool hal_adv_is_qemu(void) { return false; }
static int s_sim_brt = 85;
void hal_disp_set_brightness(int pct) { if (pct < 10) pct = 10; if (pct > 100) pct = 100; s_sim_brt = pct; }
int  hal_disp_get_brightness(void) { return s_sim_brt; }
void hal_disp_activity_poke(void) {}

void hal_disp_blit_scanline(uint16_t y, const uint16_t *rgb565_320)
{
    if (y < ADV_LCD_H && rgb565_320) {
        memcpy(s_sim_fb[y], rgb565_320, ADV_LCD_W * sizeof(uint16_t));
    }
}

void hal_disp_fill_rect(int x, int y, int w, int h, uint16_t rgb565)
{
    for (int py = y; py < y + h; py++) {
        if (py < 0 || py >= ADV_LCD_H) continue;
        for (int px = x; px < x + w; px++) {
            if (px < 0 || px >= ADV_LCD_W) continue;
            s_sim_fb[py][px] = rgb565;
        }
    }
}

void hal_disp_draw_pixel(int x, int y, uint16_t rgb565)
{
    if (x >= 0 && x < ADV_LCD_W && y >= 0 && y < ADV_LCD_H) {
        s_sim_fb[y][x] = rgb565;
    }
}

void hal_disp_clear(uint16_t rgb565)
{
    hal_disp_fill_rect(0, 0, ADV_LCD_W, ADV_LCD_H, rgb565);
}

void hal_disp_draw_text(int x, int y, const char *str, uint16_t fg, uint16_t bg)
{
    if (!str) return;
    for (int c = 0; str[c]; c++) {
        int bx = x + c * 6;
        if (bx + 6 > ADV_LCD_W) break;
        uint8_t ch = (uint8_t)str[c];
        const uint8_t *glyph = (ch >= 0x20 && ch <= 0x7E) ? font6x8_data[ch - 0x20] : font6x8_data[0];
        for (int py = 0; py < 8; py++) {
            if (y + py < 0 || y + py >= ADV_LCD_H) continue;
            uint8_t bit = (uint8_t)(1u << py);
            for (int px = 0; px < 6; px++) {
                s_sim_fb[y + py][bx + px] = (glyph[px] & bit) ? fg : bg;
            }
        }
    }
}

void hal_disp_draw_text_4x8(int x, int y, const char *str, uint16_t fg, uint16_t bg)
{
    if (!str) return;
    for (int c = 0; str[c]; c++) {
        int bx = x + c * 4;
        if (bx + 4 > ADV_LCD_W) break;
        uint8_t ch = (uint8_t)str[c];
        for (int py = 0; py < 8; py++) {
            if (y + py < 0 || y + py >= ADV_LCD_H) continue;
            uint8_t bits = gb_sdl_font_4x8[ch * 8 + py];
            s_sim_fb[y + py][bx + 0] = (bits & 0x80) ? fg : bg;
            s_sim_fb[y + py][bx + 1] = (bits & 0x40) ? fg : bg;
            s_sim_fb[y + py][bx + 2] = (bits & 0x20) ? fg : bg;
            s_sim_fb[y + py][bx + 3] = (bits & 0x10) ? fg : bg;
        }
    }
}

void hal_hud_fill_rect(int x, int y, int w, int h, uint16_t rgb565)
{
    for (int py = y; py < y + h; py++) {
        if (py < 0 || py >= ADV_HUD_H) continue;
        for (int px = x; px < x + w; px++) {
            if (px < 0 || px >= ADV_HUD_W) continue;
            s_sim_hud[py][px] = rgb565;
        }
    }
}

void hal_hud_clear(uint16_t rgb565)
{
    hal_hud_fill_rect(0, 0, ADV_HUD_W, ADV_HUD_H, rgb565);
}

void hal_hud_draw_text(int x, int y, const char *str, uint16_t fg, uint16_t bg)
{
    if (!str) return;
    for (int c = 0; str[c]; c++) {
        int bx = x + c * 6;
        if (bx + 6 > ADV_HUD_W) break;
        uint8_t ch = (uint8_t)str[c];
        const uint8_t *glyph = (ch >= 0x20 && ch <= 0x7E) ? font6x8_data[ch - 0x20] : font6x8_data[0];
        for (int py = 0; py < 8; py++) {
            if (y + py < 0 || y + py >= ADV_HUD_H) continue;
            uint8_t bit = (uint8_t)(1u << py);
            for (int px = 0; px < 6; px++) {
                s_sim_hud[y + py][bx + px] = (glyph[px] & bit) ? fg : bg;
            }
        }
    }
}

void hal_hud_status(const char *os_name, const char *line1, const char *line2, const char *line3)
{
    hal_hud_clear(ADV_COL_NAVY);
    char hdr[40];
    snprintf(hdr, sizeof(hdr), "ADV MultiOS | %-22s", os_name ? os_name : "Menu");
    hal_hud_draw_text(4, 6, hdr, ADV_COL_YELLOW, ADV_COL_NAVY);
    char mem[40];
    snprintf(mem, sizeof(mem), "RAM:%uK SD:SIM Bat:%d%%",
             (unsigned)(hal_adv_free_sram() / 1024), hal_battery_percent());
    hal_hud_draw_text(4, 22, mem, ADV_COL_CYAN, ADV_COL_NAVY);
    if (line1) hal_hud_draw_text(4, 46, line1, ADV_COL_WHITE, ADV_COL_NAVY);
    if (line2) hal_hud_draw_text(4, 64, line2, ADV_COL_GREEN, ADV_COL_NAVY);
    if (line3) hal_hud_draw_text(4, 82, line3, ADV_COL_GRAY,  ADV_COL_NAVY);
    hal_hud_draw_text(4, 114, "Fn+J: Jev AI | Fn+Esc: Menu", ADV_COL_YELLOW, ADV_COL_NAVY);
}

static int save_rgb565_ppm(const char *path, const uint16_t *fb, int w, int h)
{
    FILE *fp = fopen(path, "wb");
    if (!fp) return -1;
    fprintf(fp, "P6\n%d %d\n255\n", w, h);
    for (int i = 0; i < w * h; i++) {
        uint16_t c = fb[i];
        uint8_t rgb[3] = {
            (uint8_t)(((c >> 11) & 0x1F) * 255 / 31),
            (uint8_t)(((c >> 5)  & 0x3F) * 255 / 63),
            (uint8_t)(( c        & 0x1F) * 255 / 31),
        };
        fwrite(rgb, 1, 3, fp);
    }
    fclose(fp);
    return 0;
}

int hal_sim_save_png(const char *primary_ppm, const char *hud_ppm)
{
    int rc = 0;
    if (primary_ppm) rc |= save_rgb565_ppm(primary_ppm, &s_sim_fb[0][0], ADV_LCD_W, ADV_LCD_H);
    if (hud_ppm)     rc |= save_rgb565_ppm(hud_ppm, &s_sim_hud[0][0], ADV_HUD_W, ADV_HUD_H);
    return rc;
}

void hal_kbd_inject_str(const char *str)
{
    if (!str) return;
    for (size_t i = 0; str[i]; i++) {
        size_t next = (s_sim_kbd_w + 1) % sizeof(s_sim_kbd_q);
        if (next == s_sim_kbd_r) break;
        s_sim_kbd_q[s_sim_kbd_w] = (uint8_t)str[i];
        s_sim_kbd_w = next;
    }
}

int hal_kbd_read(uint8_t *out, size_t max_len, uint32_t timeout_ms)
{
    size_t n = 0;
    while (n < max_len && s_sim_kbd_r != s_sim_kbd_w) {
        out[n++] = s_sim_kbd_q[s_sim_kbd_r];
        s_sim_kbd_r = (s_sim_kbd_r + 1) % sizeof(s_sim_kbd_q);
    }
    if (n > 0 || timeout_ms == 0) return (int)n;
    ssize_t r = read(STDIN_FILENO, out, max_len);
    return (r >= 0) ? (int)r : 0;
}

void hal_clock_gettime(uint64_t *sec, uint32_t *nsec)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    *sec = (uint64_t)ts.tv_sec;
    *nsec = (uint32_t)ts.tv_nsec;
}
uint64_t hal_time_us(void) {
    uint64_t s; uint32_t ns;
    hal_clock_gettime(&s, &ns);
    return s * 1000000ULL + ns / 1000ULL;
}
void hal_sleep_ms(uint32_t ms) { usleep(ms * 1000); }
void hal_sleep_ns(uint64_t ns) { usleep((useconds_t)(ns / 1000ULL)); }
void hal_get_random(void *buf, size_t len) { memset(buf, 0x5A, len); }
#endif

/* ============================================================================
 * Platform-Independent 53x30 Terminal & Input Helpers
 * ============================================================================ */
const adv_display_cfg_t *hal_adv_display_cfg(void) { return &g_disp_cfg; }
bool hal_kbd_hotkey_menu_pending(void) { return s_hotkey_menu; }
bool hal_kbd_hotkey_jev_pending(void)  { return s_hotkey_jev; }
void hal_kbd_clear_hotkeys(void)       { s_hotkey_menu = false; s_hotkey_jev = false; }

void hal_term_set_colors(uint16_t fg, uint16_t bg)
{
    s_term_fg = fg;
    s_term_bg = bg;
}

static void term_scroll_up(void)
{
    memmove(&s_term_chars[0][0], &s_term_chars[1][0], (ADV_TERM_ROWS - 1) * ADV_TERM_COLS);
    memset(&s_term_chars[ADV_TERM_ROWS - 1][0], ' ', ADV_TERM_COLS);
    s_cursor_y = ADV_TERM_ROWS - 1;
    s_dirty_rows = 0x3FFFFFFFu;
}

void hal_term_flush(void)
{
    if (s_dirty_rows == 0) return;
    char row_str[ADV_TERM_COLS + 1];
    row_str[ADV_TERM_COLS] = '\0';
    for (int r = 0; r < ADV_TERM_ROWS; r++) {
        if (s_dirty_rows & (1u << r)) {
            memcpy(row_str, s_term_chars[r], ADV_TERM_COLS);
            hal_disp_draw_text(1, r * 8, row_str, s_term_fg, s_term_bg);
            if (r == s_cursor_y && s_cursor_x < ADV_TERM_COLS) {
                char cur[2] = { s_term_chars[r][s_cursor_x], '\0' };
                hal_disp_draw_text(1 + s_cursor_x * 6, r * 8, cur, s_term_bg, s_term_fg);
            }
        }
    }
    s_dirty_rows = 0;
}

void hal_term_render_scanline(uint16_t y, uint16_t *rgb565_320)
{
    if (!rgb565_320 || y >= ADV_LCD_H) return;
    for (int x = 0; x < ADV_LCD_W; x++) rgb565_320[x] = s_term_bg;
    int r = y / 8;
    int py = y % 8;
    if (r >= ADV_TERM_ROWS) return;
    uint8_t bit = (uint8_t)(1u << py);
    for (int c = 0; c < ADV_TERM_COLS; c++) {
        uint8_t ch = (uint8_t)s_term_chars[r][c];
        const uint8_t *glyph = (ch >= 0x20 && ch <= 0x7E) ? font6x8_data[ch - 0x20] : font6x8_data[0];
        bool is_cur = (r == s_cursor_y && c == s_cursor_x);
        uint16_t fg = is_cur ? s_term_bg : s_term_fg;
        uint16_t bg = is_cur ? s_term_fg : s_term_bg;
        int bx = 1 + c * 6;
        for (int px = 0; px < 6; px++) {
            rgb565_320[bx + px] = (glyph[px] & bit) ? fg : bg;
        }
    }
}

void hal_term_clear(void)
{
    memset(s_term_chars, ' ', sizeof(s_term_chars));
    s_cursor_x = 0;
    s_cursor_y = 0;
    s_dirty_rows = 0x3FFFFFFFu;
    hal_disp_clear(s_term_bg);
    hal_term_flush();
}

void hal_term_putc(char c)
{
    s_dirty_rows |= (1u << s_cursor_y);
    if (c == '\r') {
        s_cursor_x = 0;
    } else if (c == '\n') {
        s_cursor_x = 0;
        s_cursor_y++;
        if (s_cursor_y >= ADV_TERM_ROWS) term_scroll_up();
    } else if (c == '\b' || c == 0x7F) {
        if (s_cursor_x > 0) {
            s_cursor_x--;
            s_term_chars[s_cursor_y][s_cursor_x] = ' ';
        }
    } else if (c == '\t') {
        int next = (s_cursor_x + 4) & ~3;
        while (s_cursor_x < next && s_cursor_x < ADV_TERM_COLS) {
            s_term_chars[s_cursor_y][s_cursor_x++] = ' ';
        }
        if (s_cursor_x >= ADV_TERM_COLS) {
            s_cursor_x = 0;
            s_cursor_y++;
            if (s_cursor_y >= ADV_TERM_ROWS) term_scroll_up();
        }
    } else if ((uint8_t)c >= 0x20 && (uint8_t)c <= 0x7E) {
        s_term_chars[s_cursor_y][s_cursor_x++] = c;
        if (s_cursor_x >= ADV_TERM_COLS) {
            s_cursor_x = 0;
            s_cursor_y++;
            if (s_cursor_y >= ADV_TERM_ROWS) term_scroll_up();
        }
    }
    if (s_cursor_y < ADV_TERM_ROWS) {
        s_dirty_rows |= (1u << s_cursor_y);
    }
}

void hal_term_write(const char *buf, size_t len)
{
    fwrite(buf, 1, len, stdout);
    fflush(stdout);
    for (size_t i = 0; i < len; i++) {
        hal_term_putc(buf[i]);
    }
    hal_term_flush();
}

int hal_kbd_readline(char *buf, size_t max_len, bool echo_term)
{
    if (!buf || max_len < 2) return 0;
    size_t pos = 0;
    for (;;) {
        uint8_t ch = 0;
        int n = hal_kbd_read(&ch, 1, 0xFFFFFFFFu);
        if (n <= 0) continue;
        if (ch == '\r' || ch == '\n') {
            if (echo_term) hal_term_write("\n", 1);
            buf[pos] = '\0';
            return (int)pos;
        } else if ((ch == '\b' || ch == 0x7F) && pos > 0) {
            pos--;
            if (echo_term) hal_term_write("\b", 1);
        } else if (ch >= 0x20 && ch <= 0x7E && pos + 1 < max_len) {
            buf[pos++] = (char)ch;
            if (echo_term) hal_term_write((const char *)&ch, 1);
        }
    }
}
