#ifndef HAL_ADV_H
#define HAL_ADV_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * Cardputer ADV Mod Hardware Constants
 *   Primary:   Waveshare 2.4" Non-Touch SPI LCD (ILI9341, 320x240 landscape)
 *              wired to 14-pin EXT header sharing SPI3 with microSD
 *   Secondary: Built-in 1.14" ST7789V2 (240x135 landscape) on SPI2
 *   Keyboard:  TCA8418 I2C (0x34, SDA=8, SCL=9, INT=11)
 * ============================================================================ */

#define ADV_LCD_W           320
#define ADV_LCD_H           240
#define ADV_TERM_COLS       53    /* 53 * 6 = 318 px */
#define ADV_TERM_ROWS       30    /* 30 * 8 = 240 px */

#define ADV_HUD_W           240
#define ADV_HUD_H           135

/* Built-in ST7789V2 on SPI2 */
#define PIN_INT_LCD_MOSI    35
#define PIN_INT_LCD_SCLK    36
#define PIN_INT_LCD_CS      37
#define PIN_INT_LCD_DC      34
#define PIN_INT_LCD_RST     33
#define PIN_INT_LCD_BL      38

/* Shared SPI3 bus (microSD + External Waveshare 2.4" ILI9341 on EXT header) */
#define PIN_SPI3_MOSI       14
#define PIN_SPI3_MISO       39
#define PIN_SPI3_SCLK       40
#define PIN_SD_CS           12

/* Default Waveshare 2.4" ILI9341 EXT control pins (overridable via /sd/display.cfg) */
#define PIN_EXT_LCD_CS_DEF  5
#define PIN_EXT_LCD_DC_DEF  6
#define PIN_EXT_LCD_RST_DEF 3
#define PIN_EXT_LCD_BL_DEF  4

/* TCA8418 I2C Keyboard */
#define PIN_I2C_SDA         8
#define PIN_I2C_SCL         9
#define PIN_KBD_INT         11
#define TCA8418_I2C_ADDR    0x34

/* ============================================================================
 * Shared Exclusive-Ownership Static SRAM Arena (fits 512 KB SRAM, 0 PSRAM)
 * ============================================================================ */
#define ADV_SHARED_ARENA_SIZE   (144 * 1024)
#define ADV_SHARED_SCRATCH_SIZE (4 * 1024)

extern uint8_t g_shared_arena[ADV_SHARED_ARENA_SIZE];
extern uint8_t g_shared_scratch[ADV_SHARED_SCRATCH_SIZE];

/* Runtime display pin configuration (loaded from /sd/display.cfg if present) */
typedef struct {
    int  cs_pin;
    int  dc_pin;
    int  rst_pin;
    int  bl_pin;
    int  rotation;     /* 0..3, default 1 (320x240 landscape) */
    int  spi_mhz;      /* default 40 MHz */
    bool invert;       /* default false for Waveshare 2.4" ILI9341 */
    bool ext_enabled;  /* default true */
} adv_display_cfg_t;

/* RGB565 helper (host endian; HAL byte-swaps for SPI) */
#define ADV_RGB565(r, g, b) \
    ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | (((b) & 0xF8) >> 3)))

#define ADV_COL_BLACK   ADV_RGB565(0,   0,   0)
#define ADV_COL_WHITE   ADV_RGB565(255, 255, 255)
#define ADV_COL_GREEN   ADV_RGB565(80,  240, 120)
#define ADV_COL_CYAN    ADV_RGB565(80,  220, 255)
#define ADV_COL_YELLOW  ADV_RGB565(255, 220, 80)
#define ADV_COL_RED     ADV_RGB565(255, 90,  90)
#define ADV_COL_BLUE    ADV_RGB565(30,  90,  200)
#define ADV_COL_NAVY    ADV_RGB565(12,  24,  52)
#define ADV_COL_GRAY    ADV_RGB565(140, 150, 165)
#define ADV_COL_DKGRAY  ADV_RGB565(32,  38,  48)

/* Lifecycle & NVS Display Config */
int  hal_adv_init(void);
void hal_adv_deinit(void);
const adv_display_cfg_t *hal_adv_display_cfg(void);
bool hal_adv_save_display_cfg_nvs(const adv_display_cfg_t *cfg);
bool hal_adv_sd_mounted(void);
bool hal_adv_flash_disk_mounted(void);
size_t hal_adv_free_sram(void);

/* Cardputer ADV Peripherals: Battery ADC, BMI270 IMU Tilt-Mouse, ES8311 Audio */
int  hal_battery_percent(void); /* 0..100, or -1 if unavailable/QEMU */
bool hal_imu_available(void);
bool hal_imu_read_tilt(int16_t *out_dx, int16_t *out_dy);
void hal_audio_set_tone(bool enable, uint32_t freq_hz);
void hal_audio_set_volume(int pct); /* 0..100, saved to NVS */
int  hal_audio_get_volume(void);

/* Primary 320x240 Display (Zero-FB scanline streaming) */
void hal_disp_blit_scanline(uint16_t y, const uint16_t *rgb565_320);
void hal_disp_fill_rect(int x, int y, int w, int h, uint16_t rgb565);
void hal_disp_draw_pixel(int x, int y, uint16_t rgb565);
void hal_disp_clear(uint16_t rgb565);
void hal_disp_draw_text(int x, int y, const char *str, uint16_t fg, uint16_t bg);
void hal_disp_draw_text_4x8(int x, int y, const char *str, uint16_t fg, uint16_t bg);

/* 53x30 Text-Cell Terminal on 320x240 display */
void hal_term_clear(void);
void hal_term_putc(char c);
void hal_term_write(const char *buf, size_t len);
void hal_term_flush(void);
void hal_term_set_colors(uint16_t fg, uint16_t bg);
void hal_term_render_scanline(uint16_t y, uint16_t *rgb565_320);

/* Universal Zero-FB BMP Screenshot Capture (Fn+S -> /sd/screenshots/shot_NNN.bmp) */
typedef void (*hal_scanline_cb_t)(uint16_t y, uint16_t *rgb565_320, void *ctx);
bool hal_screenshot_capture_bmp(const char *path, hal_scanline_cb_t row_cb, void *ctx);
bool hal_screenshot_auto_sd(hal_scanline_cb_t row_cb, void *ctx, char *out_path, size_t out_sz);

/* Wi-Fi COM1 Hayes Modem (0x3F8..0x3FF, ATDT host:port, NVS + /sd/wifi.cfg) */
void hal_wifi_modem_init(void);
void hal_wifi_modem_deinit(void);
void hal_wifi_modem_poll(void);
bool hal_wifi_modem_port(uint16_t port);
void hal_wifi_modem_write(uint16_t port, uint8_t value);
uint8_t hal_wifi_modem_read(uint16_t port);
bool hal_wifi_save_creds_nvs(const char *ssid, const char *pass);
bool hal_wifi_is_connected(void);
void hal_wifi_status_str(char *buf, size_t buf_sz);
int  hal_wifi_http_get(const char *host, const char *path, char *out, size_t out_sz);

/* Secondary 240x135 Built-in ST7789V2 HUD */
void hal_hud_status(const char *os_name, const char *line1, const char *line2, const char *line3);
void hal_hud_clear(uint16_t rgb565);
void hal_hud_fill_rect(int x, int y, int w, int h, uint16_t rgb565);
void hal_hud_draw_text(int x, int y, const char *str, uint16_t fg, uint16_t bg);

/* Keyboard & Serial Input */
#define ADV_KEY_HOTKEY_JEV   0x1A   /* Ctrl+Z / Fn+J triggers Jev Command Chooser */
#define ADV_KEY_HOTKEY_MENU  0x1D   /* Ctrl+] / Fn+Esc returns to Multi-OS Menu */
#define ADV_KEY_HOTKEY_MOUSE 0x83   /* Fn+M toggles keyboard mouse mode */
#define ADV_KEY_HOTKEY_TURBO 0x84   /* Fn+T toggles DOS Turbo/1x speed */
#define ADV_KEY_HOTKEY_DISK  0x85   /* Fn+D hot-swaps DOS floppy image */
#define ADV_KEY_HOTKEY_SHOT  0x86   /* Fn+S captures 320x240 BMP screenshot to SD */
#define ADV_KEY_HOTKEY_SAVE  0x87   /* Fn+5 saves DOS/Windows state to SD */
#define ADV_KEY_HOTKEY_LOAD  0x88   /* Fn+9 loads DOS/Windows state from SD */
#define ADV_KEY_UP           0x8A   /* Fn+; (Cardputer Up arrow) */
#define ADV_KEY_DOWN         0x8B   /* Fn+. (Cardputer Down arrow) */
#define ADV_KEY_LEFT         0x8C   /* Fn+, (Cardputer Left arrow) */
#define ADV_KEY_RIGHT        0x8D   /* Fn+/ (Cardputer Right arrow) */
#define ADV_KEY_HOTKEY_VOLDN 0x8E   /* Fn+[ ES8311 volume down */
#define ADV_KEY_HOTKEY_VOLUP 0x8F   /* Fn+] ES8311 volume up */
#define ADV_KEY_HOTKEY_BRTDN 0x90   /* Fn+- PWM backlight brightness down */
#define ADV_KEY_HOTKEY_BRTUP 0x91   /* Fn+= PWM backlight brightness up */

void hal_disp_set_brightness(int pct);
int  hal_disp_get_brightness(void);
void hal_disp_activity_poke(void);

bool hal_telnet_start(uint16_t port);
void hal_telnet_stop(void);
bool hal_telnet_active(void);
void hal_telnet_status_str(char *out, size_t out_sz);

int  hal_kbd_read(uint8_t *out, size_t max_len, uint32_t timeout_ms);
void hal_kbd_inject_str(const char *str);
int  hal_kbd_readline(char *buf, size_t max_len, bool echo_term);
bool hal_kbd_hotkey_menu_pending(void);
bool hal_kbd_hotkey_jev_pending(void);
void hal_kbd_clear_hotkeys(void);

/* Time & RNG */
void hal_clock_gettime(uint64_t *sec, uint32_t *nsec);
uint64_t hal_time_us(void);
void hal_sleep_ms(uint32_t ms);
void hal_sleep_ns(uint64_t ns);
void hal_get_random(void *buf, size_t len);
bool hal_adv_is_qemu(void);

/* Host visual simulator hook (no-op on ESP32) */
#ifndef ESP_PLATFORM
int hal_sim_save_png(const char *primary_png, const char *hud_png);
#endif

#ifdef __cplusplus
}
#endif

#endif /* HAL_ADV_H */
