#include "dos_runtime.h"
#include "hal_adv.h"
#include "jev_engine.h"
#include "font4x8.h"

#include "gbConfig.h"
#include "gbGlobals.h"
#include "fake86.h"
#include "cpu.h"
#include "disk.h"
#include "i8253.h"
#include "i8259.h"
#include "i8237.h"
#include "ports.h"
#include "render.h"
#include "video.h"
#include "timing.h"
#include "input.h"
#include "fake86_mouse.h"
#include "guest_memory.h"
#include "cardputer_display.h"
#include "cardputer_storage.h"
#include "cardputer_rtc.h"
#include "cardputer_modem.h"
#include "cardputer_speaker.h"
#include "PS2KeyCode.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>

#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_partition.h"
#include "wear_levelling.h"
#include "esp_log.h"
static const char *TAG = "rt_dos";
#endif

/* ============================================================================
 * ADV86 Global State (previously in CardPuter86.ino)
 * ============================================================================ */
unsigned char gb_invert_color = 0;
unsigned char gb_silence = 0;
unsigned char gb_delay_tick_cpu_milis = use_lib_delay_tick_cpu_milis;
unsigned char gb_auto_delay_cpu = use_lib_delay_tick_cpu_auto;
unsigned char gb_vga_poll_milis = use_lib_vga_poll_milis;
unsigned char gb_keyboard_poll_milis = use_lib_keyboard_poll_milis;
unsigned char gb_timers_poll_milis = use_lib_timers_poll_milis;
unsigned char gb_frec_speaker_low = 0;
unsigned char gb_frec_speaker_high = 0;
unsigned char gb_cont_frec_speaker = 0;
volatile int gb_frecuencia01 = 0;
volatile int gb_volumen01 = 0;
unsigned char gb_use_remap_cartdridge = 0;
unsigned char gb_use_snarare_madmix = 0;
unsigned char gb_font_8x8 = 1;
unsigned int lasttick = 0;
unsigned char gb_reset = 0;
unsigned char gb_id_cur_com = 0;
unsigned char tiempo_vga = 0;
unsigned int jj_ini_cpu = 0, jj_end_cpu = 0, jj_ini_vga = 0, jj_end_vga = 0;
unsigned int gb_cpu_timer_before = 0, gb_cpu_timer_cur = 0;
unsigned int gb_max_cpu_ticks = 0, gb_min_cpu_ticks = 0, gb_cur_cpu_ticks = 0;
unsigned int gb_max_vga_ticks = 0, gb_min_vga_ticks = 0, gb_cur_vga_ticks = 0;
unsigned long tickgap = 0;
unsigned char port3da = 0;
unsigned char gb_key_cur[80];
unsigned char gb_key_before[80];
const unsigned char palettecga[16] = {
    0x00, 0xAA, 0x00, 0xAA, 0x00, 0xAA, 0x00, 0xAA,
    0x55, 0xFF, 0x55, 0xFF, 0x55, 0xFF, 0x55, 0xFF
};
unsigned char gbKeepAlive = 0;
unsigned char vidmode = 3;
unsigned char gb_force_set_cga = 0;
unsigned char gb_force_load_com = 0;
unsigned char gb_force_boot = 0;
unsigned char gb_portramTiny[51];
void *gb_portTiny_write_callback[5];
void *gb_portTiny_read_callback[5];
unsigned char cf = 0;
unsigned char hdcount = 0;
unsigned char running = 0;
unsigned char gb_video_cga[16384];
unsigned char slowsystem = 0;
unsigned short int constantw = 0, constanth = 0;
unsigned char bootdrive = 0;
unsigned char speakerenabled = 0;
unsigned char renderbenchmark = 0;
unsigned int gb_keyboard_time_before = 0, gb_keyboard_time_cur = 0;
unsigned int gb_ini_vga = 0, gb_cur_vga = 0;
unsigned char scrmodechange = 0;
unsigned int x = 0, y = 0;
unsigned short int segregs[4];
volatile unsigned char keymap[256];
volatile unsigned char oldKeymap[256];

unsigned short int gb_palette_rgb565[16];
unsigned short int gb_palette_text_rgb565[16];
unsigned char *gb_frame_buffer = NULL;

extern uint64_t totalexec;
extern uint16_t cursy, cursx, cols, rows;
extern void doscrmodechange(void);
extern void VideoThreadPoll(void);
extern void timing(void);

/* ============================================================================
 * 512 KB Guest RAM via 128 KB LRU Page Cache (in g_shared_arena) + Flash Swap
 * ============================================================================ */
static const uint32_t DOS_PAGE_SIZE = 4096;
static const uint16_t DOS_GUEST_PAGES = gb_max_ram / 4096; /* 128 pages = 512 KB */
static const uint8_t  DOS_CACHE_PAGES = 32;                /* 32 * 4KB = 128 KB in g_shared_arena */
static const int8_t   DOS_NO_SLOT = -1;
static const uint8_t  DOS_NO_PAGE = 0xFF;

static const uint8_t  DOS_PINNED_PAGES = 4;                /* Pin 0x00000..0x03FFF (IVT/BDA/DOS) */
static uint8_t  *s_cache_data = NULL;
static int8_t    s_page_to_slot[128];
static uint8_t   s_slot_page[32];
static uint64_t  s_slot_age[32];
static bool      s_slot_dirty[32];
static uint8_t   s_swap_valid[16];
static uint64_t  s_access_clock = 0;
static uint32_t  s_cache_hits = 0;
static uint32_t  s_cache_misses = 0;
static bool      s_mode_512k = false;

/*
 * 512 KB DOS Swap backed by microSD file (/sd/.dos_swap.bin) — ZERO internal Flash wear!
 * Falls back cleanly to 128 KB pure-SRAM mode when no microSD card is mounted.
 */
static FILE *s_swap_fp = NULL;

static bool swap_mount(void)
{
    if (s_swap_fp) return true;
#ifdef ESP_PLATFORM
    if (!hal_adv_sd_mounted()) {
        ESP_LOGI(TAG, "No microSD mounted: using 128 KB pure-SRAM mode (zero Flash wear)");
        return false;
    }
    const char *swap_path = "/sd/.dos_swap.bin";
#else
    const char *swap_path = "/tmp/.dos_swap.bin";
#endif
    s_swap_fp = fopen(swap_path, "r+b");
    if (!s_swap_fp) {
        s_swap_fp = fopen(swap_path, "w+b");
    }
    if (!s_swap_fp) {
#ifdef ESP_PLATFORM
        ESP_LOGW(TAG, "Could not open %s; falling back to 128 KB pure-SRAM", swap_path);
#endif
        return false;
    }
    /* Ensure file is at least 512 KB (pre-allocated once, reused on subsequent boots) */
    fseek(s_swap_fp, 0, SEEK_END);
    long cur_sz = ftell(s_swap_fp);
    if (cur_sz < (long)gb_max_ram) {
        uint8_t zero[512];
        memset(zero, 0, sizeof(zero));
        fseek(s_swap_fp, 0, SEEK_SET);
        for (uint32_t off = 0; off < gb_max_ram; off += sizeof(zero)) {
            if (fwrite(zero, 1, sizeof(zero), s_swap_fp) != sizeof(zero)) {
                fclose(s_swap_fp);
                s_swap_fp = NULL;
                return false;
            }
        }
        fflush(s_swap_fp);
    }
    setvbuf(s_swap_fp, NULL, _IONBF, 0);
#ifdef ESP_PLATFORM
    ESP_LOGI(TAG, "Mounted 512 KB microSD swap file: %s (zero internal Flash wear)", swap_path);
#endif
    return true;
}

static void swap_unmount(void)
{
    if (s_swap_fp) {
        fclose(s_swap_fp);
        s_swap_fp = NULL;
    }
}

static bool swap_write_back(uint8_t slot)
{
    if (!s_slot_dirty[slot] || s_slot_page[slot] == DOS_NO_PAGE) return true;
    if (!s_swap_fp) return false;
    long off = (long)((size_t)s_slot_page[slot] * DOS_PAGE_SIZE);
    if (fseek(s_swap_fp, off, SEEK_SET) != 0 ||
        fwrite(s_cache_data + slot * DOS_PAGE_SIZE, 1, DOS_PAGE_SIZE, s_swap_fp) != DOS_PAGE_SIZE) {
        return false;
    }
    s_swap_valid[s_slot_page[slot] >> 3] |= (uint8_t)(1u << (s_slot_page[slot] & 7));
    s_slot_dirty[slot] = false;
    return true;
}

static int8_t load_page(uint8_t page)
{
    /* Fast path: pinned low-memory pages 0..3 stay permanently in SRAM slots 0..3 */
    if (page < DOS_PINNED_PAGES) {
        s_cache_hits++;
        return (int8_t)page;
    }
    int8_t slot = s_page_to_slot[page];
    if (slot != DOS_NO_SLOT) {
        s_cache_hits++;
        s_slot_age[slot] = ++s_access_clock;
        return slot;
    }
    s_cache_misses++;
    uint8_t victim = DOS_PINNED_PAGES;
    for (uint8_t i = DOS_PINNED_PAGES; i < DOS_CACHE_PAGES; i++) {
        if (s_slot_page[i] == DOS_NO_PAGE) { victim = i; break; }
        if (s_slot_age[i] < s_slot_age[victim]) victim = i;
    }
    if (!swap_write_back(victim)) return DOS_NO_SLOT;
    if (s_slot_page[victim] != DOS_NO_PAGE) s_page_to_slot[s_slot_page[victim]] = DOS_NO_SLOT;

    uint8_t *dst = s_cache_data + victim * DOS_PAGE_SIZE;
    if (s_swap_valid[page >> 3] & (1u << (page & 7))) {
        if (!s_swap_fp ||
            fseek(s_swap_fp, (long)((size_t)page * DOS_PAGE_SIZE), SEEK_SET) != 0 ||
            fread(dst, 1, DOS_PAGE_SIZE, s_swap_fp) != DOS_PAGE_SIZE) {
            return DOS_NO_SLOT;
        }
    } else {
        memset(dst, 0, DOS_PAGE_SIZE);
    }
    s_slot_page[victim] = page;
    s_slot_age[victim] = ++s_access_clock;
    s_slot_dirty[victim] = false;
    s_page_to_slot[page] = victim;
    return victim;
}

bool guest_memory_init(void)
{
    s_cache_data = g_shared_arena; /* 128 KB slice at offset 0 of shared 160 KB arena */
    s_mode_512k = swap_mount();
    guest_memory_clear();
    return true;
}

bool guest_memory_set_512k_enabled(bool enabled)
{
    if (enabled && !swap_mount()) return false;
    s_mode_512k = enabled;
    guest_memory_clear();
    return true;
}

bool guest_memory_512k_enabled(void) { return s_mode_512k; }
uint32_t guest_memory_size(void) { return s_mode_512k ? gb_max_ram : (128u * 1024u); }

void guest_memory_clear(void)
{
    memset(s_page_to_slot, DOS_NO_SLOT, sizeof(s_page_to_slot));
    memset(s_slot_page, DOS_NO_PAGE, sizeof(s_slot_page));
    memset(s_slot_age, 0, sizeof(s_slot_age));
    memset(s_slot_dirty, 0, sizeof(s_slot_dirty));
    memset(s_swap_valid, 0, sizeof(s_swap_valid));
    s_access_clock = 0;
    s_cache_hits = 0;
    s_cache_misses = 0;
    if (s_cache_data) memset(s_cache_data, 0, DOS_CACHE_PAGES * DOS_PAGE_SIZE);
    for (uint8_t p = 0; p < DOS_PINNED_PAGES; p++) {
        s_page_to_slot[p] = (int8_t)p;
        s_slot_page[p] = p;
    }
}

uint8_t guest_memory_read(uint32_t address)
{
    if (!s_cache_data || address >= guest_memory_size()) return 0xFF;
    if (!s_mode_512k) return s_cache_data[address];
    uint8_t page = (uint8_t)(address >> 12);
    int8_t slot = load_page(page);
    if (slot == DOS_NO_SLOT) return 0xFF;
    return s_cache_data[((uint32_t)slot << 12) | (address & 0xFFFu)];
}

void guest_memory_write(uint32_t address, uint8_t value)
{
    if (!s_cache_data || address >= guest_memory_size()) return;
    if (!s_mode_512k) { s_cache_data[address] = value; return; }
    uint8_t page = (uint8_t)(address >> 12);
    int8_t slot = load_page(page);
    if (slot == DOS_NO_SLOT) return;
    uint32_t idx = ((uint32_t)slot << 12) | (address & 0xFFFu);
    if (s_cache_data[idx] != value) {
        s_cache_data[idx] = value;
        s_slot_dirty[slot] = true;
    }
}

/* ============================================================================
 * 320x240 Waveshare ILI9341 Direct Scanline CGA/Text Renderer (Zero-FB!)
 * ============================================================================ */
static const uint16_t s_cga_text_pal[16] = {
    ADV_RGB565(0,   0,   0),   ADV_RGB565(0,   0,   170),
    ADV_RGB565(0,   170, 0),   ADV_RGB565(0,   170, 170),
    ADV_RGB565(170, 0,   0),   ADV_RGB565(170, 0,   170),
    ADV_RGB565(170, 85,  0),   ADV_RGB565(170, 170, 170),
    ADV_RGB565(85,  85,  85),  ADV_RGB565(85,  85,  255),
    ADV_RGB565(85,  255, 85),  ADV_RGB565(85,  255, 255),
    ADV_RGB565(255, 85,  85),  ADV_RGB565(255, 85,  255),
    ADV_RGB565(255, 255, 85),  ADV_RGB565(255, 255, 255),
};

static const uint16_t s_cga_gfx_pal[4] = {
    ADV_RGB565(0, 0, 0), ADV_RGB565(85, 255, 255),
    ADV_RGB565(255, 85, 255), ADV_RGB565(255, 255, 255)
};

void init_tft_palette(void)
{
    memcpy(gb_palette_text_rgb565, s_cga_text_pal, sizeof(s_cga_text_pal));
    memcpy(gb_palette_rgb565, s_cga_text_pal, sizeof(s_cga_text_pal));
}
void InitPaletaCGA(void)     { init_tft_palette(); }
void InitPaletaCGA2(void)    { init_tft_palette(); }
void InitPaletaCGAgray(void) { init_tft_palette(); }
void InitPaletaPCJR(void)    { init_tft_palette(); }

void cardputer_display_init(void)
{
    init_tft_palette();
    hal_disp_clear(ADV_COL_BLACK);
    hal_disp_fill_rect(0, 0, ADV_LCD_W, 18, ADV_COL_BLUE);
    hal_disp_draw_text(4, 5, "ADV86 DOS / Win 1.01 & 2.03 (320x200 1:1)", ADV_COL_WHITE, ADV_COL_BLUE);
    hal_disp_fill_rect(0, 220, ADV_LCD_W, 20, ADV_COL_NAVY);
    hal_disp_draw_text(4, 226, "Fn+J:Jev | Fn+M:Mouse | Fn+S:BMP | SD-Swap", ADV_COL_YELLOW, ADV_COL_NAVY);
}

void cardputer_display_clear(unsigned char color_index)
{
    hal_disp_fill_rect(0, 20, ADV_LCD_W, 200, s_cga_text_pal[color_index & 0x0F]);
}
void cardputer_update(void) {}
void cardputer_display_update_mode_button(void) {}
bool cardputer_display_navigation_active(void) { return false; }
void tft_log(const char *msg) { (void)msg; }
void tft_log_num(const char *msg, unsigned long num) { (void)msg; (void)num; }

static bool s_kbd_mouse_mode = false;

static void composite_mouse_cursor(int cy, uint16_t *line)
{
    if (!fake86_mouse_visible() && !s_kbd_mouse_mode) return;
    int mx = (int)fake86_mouse_x() / 2; /* 640 -> 320 */
    int my = (int)fake86_mouse_y();
    int dy = cy - my;
    if (dy < 0 || dy >= 9) return;
    /* 9-row crisp arrow cursor: 1=black outline, 2=white fill */
    static const uint8_t cur[9][7] = {
        {1,0,0,0,0,0,0},
        {1,1,0,0,0,0,0},
        {1,2,1,0,0,0,0},
        {1,2,2,1,0,0,0},
        {1,2,2,2,1,0,0},
        {1,2,2,2,2,1,0},
        {1,2,2,1,1,1,1},
        {1,2,1,0,0,0,0},
        {1,1,0,0,0,0,0},
    };
    for (int dx = 0; dx < 7; dx++) {
        int px = mx + dx;
        if (px < 0 || px >= ADV_LCD_W) continue;
        uint8_t p = cur[dy][dx];
        if (p == 1) line[px] = ADV_COL_BLACK;
        else if (p == 2) line[px] = ADV_COL_WHITE;
    }
}

static void dos_render_cga_row(int cy, bool emulated_graphics_mode, uint16_t *line)
{
    if (!emulated_graphics_mode) {
        int row = cy >> 3;
        int py  = cy & 7;
        for (int col = 0; col < 80; col++) {
            int off = (row * 80 + col) * 2;
            uint8_t ch = gb_video_cga[off];
            uint8_t attr = gb_video_cga[off + 1];
            uint16_t fg = s_cga_text_pal[attr & 0x0F];
            uint16_t bg = s_cga_text_pal[(attr >> 4) & 0x07];
            uint8_t bits = gb_sdl_font_4x8[ch * 8 + py];
            int bx = col * 4;
            line[bx + 0] = (bits & 0x80) ? fg : bg;
            line[bx + 1] = (bits & 0x40) ? fg : bg;
            line[bx + 2] = (bits & 0x20) ? fg : bg;
            line[bx + 3] = (bits & 0x10) ? fg : bg;
        }
    } else if (vidmode == 6) {
        static const uint16_t aa_lut[4] = {
            ADV_RGB565(0, 0, 0),
            ADV_RGB565(120, 120, 120),
            ADV_RGB565(120, 120, 120),
            ADV_RGB565(255, 255, 255),
        };
        int bank = (cy & 1) ? 0x2000 : 0;
        int row_off = bank + (cy >> 1) * 80;
        for (int bx = 0; bx < 80; bx++) {
            uint8_t b = gb_video_cga[(row_off + bx) & 0x3FFF];
            int px = bx * 4;
            line[px + 0] = aa_lut[(b >> 6) & 3];
            line[px + 1] = aa_lut[(b >> 4) & 3];
            line[px + 2] = aa_lut[(b >> 2) & 3];
            line[px + 3] = aa_lut[b & 3];
        }
    } else {
        int bank = (cy & 1) ? 0x2000 : 0;
        int row_off = bank + (cy >> 1) * 80;
        for (int bx = 0; bx < 80; bx++) {
            uint8_t b = gb_video_cga[(row_off + bx) & 0x3FFF];
            int px = bx * 4;
            line[px + 0] = s_cga_gfx_pal[(b >> 6) & 3];
            line[px + 1] = s_cga_gfx_pal[(b >> 4) & 3];
            line[px + 2] = s_cga_gfx_pal[(b >> 2) & 3];
            line[px + 3] = s_cga_gfx_pal[b & 3];
        }
    }
    composite_mouse_cursor(cy, line);
}

static void dos_bmp_row_cb(uint16_t y, uint16_t *rgb565_320, void *ctx)
{
    (void)ctx;
    if (y < 20) {
        for (int i = 0; i < ADV_LCD_W; i++) rgb565_320[i] = ADV_COL_BLUE;
    } else if (y < 220) {
        dos_render_cga_row((int)y - 20, vidmode >= 4, rgb565_320);
    } else {
        for (int i = 0; i < ADV_LCD_W; i++) rgb565_320[i] = ADV_COL_NAVY;
    }
}

void tft_blit_scaled(bool emulated_graphics_mode)
{
    uint16_t line[ADV_LCD_W];
    for (int cy = 0; cy < 200; cy++) {
        dos_render_cga_row(cy, emulated_graphics_mode, line);
        hal_disp_blit_scanline((uint16_t)(20 + cy), line);
    }
}

/* ============================================================================
 * Disk Image Storage Adapter (/sd/dos/*.img or /flash/cardputer86.img)
 * ============================================================================ */
CardputerDiskImage gb_disk_image;
CardputerDiskImage gb_disk_drives[CARDPUTER_DRIVE_COUNT];
static FILE *s_disk_fp = NULL;

static bool open_dos_image(const char *path)
{
    memset(&gb_disk_image, 0, sizeof(gb_disk_image));
    memset(gb_disk_drives, 0, sizeof(gb_disk_drives));
    if (s_disk_fp) { fclose(s_disk_fp); s_disk_fp = NULL; }
    if (!path || !path[0]) return false;

    s_disk_fp = fopen(path, "r+b");
    if (!s_disk_fp) s_disk_fp = fopen(path, "rb");
    if (!s_disk_fp) return false;

    fseek(s_disk_fp, 0, SEEK_END);
    long sz = ftell(s_disk_fp);
    fseek(s_disk_fp, 0, SEEK_SET);
    if (sz < 512) { fclose(s_disk_fp); s_disk_fp = NULL; return false; }

    gb_disk_image.mounted = true;
    gb_disk_image.storage = CARDPUTER_STORAGE_SD;
    gb_disk_image.drive = 0;
    gb_disk_image.size = (uint32_t)sz;
    int slot = 0;
    if (sz <= 368640) {
        gb_disk_image.cylinders = 40; gb_disk_image.heads = 2; gb_disk_image.sectors = 9;
    } else if (sz <= 737280) {
        gb_disk_image.cylinders = 80; gb_disk_image.heads = 2; gb_disk_image.sectors = 9;
    } else if (sz <= 1474560) {
        gb_disk_image.cylinders = 80; gb_disk_image.heads = 2; gb_disk_image.sectors = 18;
    } else {
        gb_disk_image.drive = 0x80;
        gb_disk_image.heads = 16; gb_disk_image.sectors = 63;
        gb_disk_image.cylinders = (uint16_t)(sz / (512 * 16 * 63));
        slot = 2;
    }
    strncpy(gb_disk_image.path, path, sizeof(gb_disk_image.path) - 1);
    gb_disk_drives[slot] = gb_disk_image;
    return true;
}

bool cardputer_storage_drive_geometry(uint8_t drive, uint16_t *cylinders, uint8_t *heads, uint8_t *sectors)
{
    if (!gb_disk_image.mounted || drive != gb_disk_image.drive) return false;
    if (cylinders) *cylinders = gb_disk_image.cylinders;
    if (heads) *heads = gb_disk_image.heads;
    if (sectors) *sectors = gb_disk_image.sectors;
    return true;
}

uint8_t cardputer_storage_hard_drive_count(void)
{
    return (gb_disk_image.mounted && gb_disk_image.drive >= 0x80) ? 1 : 0;
}

bool cardputer_storage_read_sector(uint8_t drive, unsigned long lba, unsigned char *buffer)
{
    if (!s_disk_fp || !gb_disk_image.mounted || drive != gb_disk_image.drive) return false;
    if (fseek(s_disk_fp, (long)(lba * 512UL), SEEK_SET) != 0) return false;
    return fread(buffer, 1, 512, s_disk_fp) == 512;
}

bool cardputer_storage_write_sector(uint8_t drive, unsigned long lba, const unsigned char *buffer)
{
    if (!s_disk_fp || !gb_disk_image.mounted || drive != gb_disk_image.drive) return false;
    if (fseek(s_disk_fp, (long)(lba * 512UL), SEEK_SET) != 0) return false;
    bool ok = fwrite(buffer, 1, 512, s_disk_fp) == 512;
    fflush(s_disk_fp);
    return ok;
}

bool cardputer_storage_read_sector(unsigned long lba, unsigned char *buffer) {
    return cardputer_storage_read_sector(gb_disk_image.drive, lba, buffer);
}
bool cardputer_storage_write_sector(unsigned long lba, const unsigned char *buffer) {
    return cardputer_storage_write_sector(gb_disk_image.drive, lba, buffer);
}

/* ============================================================================
 * RTC, Speaker, and COM1 8250 UART Adapter
 * ============================================================================ */
static uint8_t s_rtc_reg = 0;
static CardputerRtcTime s_rtc_base = { 2026, 12, 10, 12, 0, 0 };

void cardputer_rtc_init(void) {}
CardputerRtcTime cardputer_rtc_now(void) {
    CardputerRtcTime t = s_rtc_base;
    uint64_t s = hal_time_us() / 1000000ULL;
    t.second = (uint8_t)(s % 60);
    t.minute = (uint8_t)((s / 60) % 60);
    t.hour   = (uint8_t)((12 + s / 3600) % 24);
    return t;
}
bool cardputer_rtc_set(const CardputerRtcTime &time) { s_rtc_base = time; return true; }
bool cardputer_rtc_persist_now(void) { return true; }
void cardputer_rtc_select_register(uint8_t reg) { s_rtc_reg = reg & 0x7F; }
static uint8_t to_bcd(uint8_t v) { return (uint8_t)(((v / 10) << 4) | (v % 10)); }
uint8_t cardputer_rtc_read_selected(void) {
    CardputerRtcTime t = cardputer_rtc_now();
    switch (s_rtc_reg) {
        case 0x00: return to_bcd(t.second);
        case 0x02: return to_bcd(t.minute);
        case 0x04: return to_bcd(t.hour);
        case 0x07: return to_bcd(t.day);
        case 0x08: return to_bcd(t.month);
        case 0x09: return to_bcd((uint8_t)(t.year % 100));
        case 0x0B: return 0x02;
        case 0x0D: return 0x80;
        default:   return 0;
    }
}

/* Wire DOS COM1 (0x3F8..0x3FF) to real Wi-Fi Hayes Modem in hal_wifi_modem.c */
void cardputer_modem_init(void)  { hal_wifi_modem_init(); }
void cardputer_modem_poll(void)  { hal_wifi_modem_poll(); }
bool cardputer_modem_port(uint16_t port) { return hal_wifi_modem_port(port); }
void cardputer_modem_write(uint16_t port, uint8_t value) { hal_wifi_modem_write(port, value); }
uint8_t cardputer_modem_read(uint16_t port) { return hal_wifi_modem_read(port); }

extern "C" {
void cardputer_speaker_init(void) {}
void cardputer_speaker_write_sample(int16_t sample) { (void)sample; }
void cardputer_speaker_mute(void) { hal_audio_set_tone(false, 0); }
bool cardputer_speaker_task_running(void) { return true; }
void cardputer_speaker_set_pc_speaker(uint8_t gate, uint8_t data, uint32_t divisor) {
    if (gate && data && divisor > 0) {
        uint32_t hz = 1193180u / divisor;
        hal_audio_set_tone(true, hz);
    } else {
        hal_audio_set_tone(false, 0);
    }
}
}

/* ============================================================================
 * Hot-Swap Floppy Picker on 1.14" HUD (Fn+D) — keeps 2.4" screen intact!
 * ============================================================================ */
static void dos_hud_hotswap_floppy(void)
{
    char names[6][40];
    int count = 0;
    DIR *d = opendir("/sd/dos");
    if (d) {
        struct dirent *ent;
        while ((ent = readdir(d)) != NULL && count < 6) {
            const char *n = ent->d_name;
            size_t len = strlen(n);
            if (len > 4 && strcasecmp(n + len - 4, ".img") == 0) {
                snprintf(names[count++], sizeof(names[0]), "%s", n);
            }
        }
        closedir(d);
    }
    if (count == 0) {
        hal_hud_status("DOS Floppy Swap", "No /sd/dos/*.img found", "Insert SD with .img files", "Press any key...");
        uint8_t dummy = 0;
        hal_kbd_read(&dummy, 1, 1500);
        return;
    }
    char l1[40], l2[40], l3[40];
    snprintf(l1, sizeof(l1), "1:%s %s", names[0], (count > 1) ? names[1] : "");
    snprintf(l2, sizeof(l2), "%s%s %s", (count > 2) ? "3:" : "", (count > 2) ? names[2] : "", (count > 3) ? names[3] : "");
    snprintf(l3, sizeof(l3), "Pick 1-%d (q=cancel)", count);
    hal_hud_status("Hot-Swap Drive A:", l1, l2, l3);

    uint8_t ch = 0;
    if (hal_kbd_read(&ch, 1, 8000) == 1 && ch >= '1' && ch <= (uint8_t)('0' + count)) {
        char full[96];
        snprintf(full, sizeof(full), "/sd/dos/%s", names[ch - '1']);
        if (open_dos_image(full)) {
            hal_hud_status("Drive A: Swapped!", names[ch - '1'], "Hot-swap active", "Returning to DOS...");
        }
    }
}

/* ============================================================================
 * Instant DOS / Windows 1.01 & 2.03 Save & Load States (Fn+5 Save / Fn+9 Load)
 * Streams 512 KB guest RAM + 8086 CPU + CGA VRAM + PIT/PIC to /sd/dos/state.sav
 * ============================================================================ */
extern void cpu_serialize_state(uint8_t out[40]);
extern void cpu_deserialize_state(const uint8_t in[40]);
extern struct i8253_s i8253;
extern struct structpic i8259;

typedef struct {
    char     magic[8];          /* "ADV86SV1" */
    uint32_t ram_size;
    uint8_t  vidmode;
    uint8_t  mode_512k;
    uint8_t  pad[2];
    uint8_t  cpu[40];
    uint8_t  portram[51];
    uint8_t  swap_valid[16];
    struct i8253_s pit;
    struct structpic pic;
} dos_savestate_hdr_t;

static const char *dos_default_save_path(void)
{
#ifdef ESP_PLATFORM
    return "/sd/dos/state_0.sav";
#else
    return "/tmp/dos_state_0.sav";
#endif
}

static void dos_slot_save_path(int slot, char *out, size_t out_sz)
{
    if (slot < 0 || slot > 9) slot = 0;
#ifdef ESP_PLATFORM
    snprintf(out, out_sz, "/sd/dos/state_%d.sav", slot);
#else
    snprintf(out, out_sz, "/tmp/dos_state_%d.sav", slot);
#endif
}

static int dos_hud_pick_save_slot(bool is_load)
{
    char used[36] = "Used:";
    int found = 0;
    for (int s = 0; s <= 9; s++) {
        char p[40];
        dos_slot_save_path(s, p, sizeof(p));
        FILE *f = fopen(p, "rb");
        if (f) {
            fclose(f);
            char tag[4];
            snprintf(tag, sizeof(tag), " %d", s);
            if (strlen(used) + 3 < sizeof(used)) strcat(used, tag);
            found++;
        }
    }
    if (!found) snprintf(used, sizeof(used), "Used: (none yet)");

    hal_hud_status(is_load ? "Load State (0-9)" : "Save State (0-9)",
                   used,
                   "Press 0-9 (Enter=0)",
                   "q / Esc = Cancel");
    uint8_t k = 0;
    if (hal_kbd_read(&k, 1, 15000) <= 0) return -1;
    if (k >= '0' && k <= '9') return (int)(k - '0');
    if (k == '\n' || k == '\r') return 0;
    return -1;
}

extern "C" bool rt_dos_save_state(const char *path)
{
    const char *p = (path && path[0]) ? path : dos_default_save_path();
    FILE *fp = fopen(p, "wb");
    if (!fp) return false;

    /* Flush all dirty LRU pages to backing swap first */
    if (s_mode_512k) {
        for (uint8_t s = 0; s < DOS_CACHE_PAGES; s++) {
            swap_write_back(s);
        }
    }

    dos_savestate_hdr_t hdr;
    memset(&hdr, 0, sizeof(hdr));
    memcpy(hdr.magic, "ADV86SV1", 8);
    hdr.ram_size  = guest_memory_size();
    hdr.vidmode   = vidmode;
    hdr.mode_512k = s_mode_512k ? 1 : 0;
    cpu_serialize_state(hdr.cpu);
    memcpy(hdr.portram, gb_portramTiny, sizeof(hdr.portram));
    memcpy(hdr.swap_valid, s_swap_valid, sizeof(hdr.swap_valid));
    hdr.pit = i8253;
    hdr.pic = i8259;

    bool ok = (fwrite(&hdr, 1, sizeof(hdr), fp) == sizeof(hdr)) &&
              (fwrite(gb_video_cga, 1, sizeof(gb_video_cga), fp) == sizeof(gb_video_cga));

    if (s_mode_512k && !s_swap_fp) swap_mount();
    if (ok) {
        uint8_t pg[DOS_PAGE_SIZE];
        uint32_t pages = hdr.ram_size / DOS_PAGE_SIZE;
        for (uint32_t i = 0; i < pages && ok; i++) {
            if (!s_mode_512k) {
                memcpy(pg, s_cache_data + i * DOS_PAGE_SIZE, DOS_PAGE_SIZE);
            } else if (i < DOS_PINNED_PAGES) {
                memcpy(pg, s_cache_data + i * DOS_PAGE_SIZE, DOS_PAGE_SIZE);
            } else if (s_swap_valid[i >> 3] & (1u << (i & 7))) {
                if (!s_swap_fp || fseek(s_swap_fp, (long)(i * DOS_PAGE_SIZE), SEEK_SET) != 0 ||
                    fread(pg, 1, DOS_PAGE_SIZE, s_swap_fp) != DOS_PAGE_SIZE) {
                    ok = false; break;
                }
            } else {
                memset(pg, 0, DOS_PAGE_SIZE);
            }
            if (fwrite(pg, 1, DOS_PAGE_SIZE, fp) != DOS_PAGE_SIZE) ok = false;
        }
    }
    fclose(fp);
    return ok;
}

extern "C" bool rt_dos_load_state(const char *path)
{
    const char *p = (path && path[0]) ? path : dos_default_save_path();
    FILE *fp = fopen(p, "rb");
    if (!fp) return false;

    dos_savestate_hdr_t hdr;
    if (fread(&hdr, 1, sizeof(hdr), fp) != sizeof(hdr) ||
        memcmp(hdr.magic, "ADV86SV1", 8) != 0 ||
        hdr.ram_size > guest_memory_size()) {
        fclose(fp);
        return false;
    }
    if (fread(gb_video_cga, 1, sizeof(gb_video_cga), fp) != sizeof(gb_video_cga)) {
        fclose(fp);
        return false;
    }

    if (s_mode_512k && !s_swap_fp) swap_mount();
    guest_memory_clear();
    uint8_t pg[DOS_PAGE_SIZE];
    uint32_t pages = hdr.ram_size / DOS_PAGE_SIZE;
    bool ok = true;
    for (uint32_t i = 0; i < pages && ok; i++) {
        if (fread(pg, 1, DOS_PAGE_SIZE, fp) != DOS_PAGE_SIZE) { ok = false; break; }
        if (!s_mode_512k || i < DOS_PINNED_PAGES) {
            memcpy(s_cache_data + i * DOS_PAGE_SIZE, pg, DOS_PAGE_SIZE);
        } else if (s_swap_fp) {
            if (fseek(s_swap_fp, (long)(i * DOS_PAGE_SIZE), SEEK_SET) != 0 ||
                fwrite(pg, 1, DOS_PAGE_SIZE, s_swap_fp) != DOS_PAGE_SIZE) {
                ok = false; break;
            }
            s_swap_valid[i >> 3] |= (uint8_t)(1u << (i & 7));
        }
    }
    fclose(fp);
    if (!ok) return false;

    cpu_deserialize_state(hdr.cpu);
    memcpy(gb_portramTiny, hdr.portram, sizeof(hdr.portram));
    i8253 = hdr.pit;
    i8259 = hdr.pic;
    vidmode = hdr.vidmode;
    tft_blit_scaled(vidmode >= 4);
    return true;
}

/* ============================================================================
 * Public rt_dos_run Entry Point
 * ============================================================================ */
static uint8_t ascii_to_xt_scancode(char c)
{
    if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    switch (c) {
        case '\r': case '\n': return 28;
        case '\b': case 0x7F: return 14;
        case ' ': return 57;
        case '1': return 2;  case '2': return 3;  case '3': return 4;  case '4': return 5;
        case '5': return 6;  case '6': return 7;  case '7': return 8;  case '8': return 9;
        case '9': return 10; case '0': return 11; case '-': return 12; case '=': return 13;
        case 'q': return 16; case 'w': return 17; case 'e': return 18; case 'r': return 19;
        case 't': return 20; case 'y': return 21; case 'u': return 22; case 'i': return 23;
        case 'o': return 24; case 'p': return 25;
        case 'a': return 30; case 's': return 31; case 'd': return 32; case 'f': return 33;
        case 'g': return 34; case 'h': return 35; case 'j': return 36; case 'k': return 37;
        case 'l': return 38; case ';': return 39; case '\'': return 40;
        case 'z': return 44; case 'x': return 45; case 'c': return 46; case 'v': return 47;
        case 'b': return 48; case 'n': return 49; case 'm': return 50;
        case ',': return 51; case '.': return 52; case '/': return 53;
        default: return 0;
    }
}

extern "C" int64_t rt_dos_run(const char *img_path, uint32_t max_steps)
{
    memset(gb_video_cga, 0, sizeof(gb_video_cga));
    memset((void *)keymap, 1, sizeof(keymap));
    memset((void *)oldKeymap, 1, sizeof(oldKeymap));
    memset(gb_key_cur, 1, sizeof(gb_key_cur));
    memset(gb_key_before, 1, sizeof(gb_key_before));
    memset(gb_portramTiny, 0, sizeof(gb_portramTiny));
    memset(gb_portTiny_write_callback, 0, sizeof(gb_portTiny_write_callback));
    memset(gb_portTiny_read_callback, 0, sizeof(gb_portTiny_read_callback));
    totalexec = 0;
    vidmode = 3;
    scrmodechange = 0;
    s_kbd_mouse_mode = false;
    bool turbo_mode = true;

    if (!guest_memory_init()) {
        return -1;
    }

    const char *chosen_img = img_path;
    if (!chosen_img || !chosen_img[0]) {
        const char *candidates[] = {
            "/sd/dos/cardputer86.img",
            "/sd/dos/win1.img",
            "/flash/cardputer86.img",
            NULL
        };
        for (int i = 0; candidates[i]; i++) {
            FILE *probe = fopen(candidates[i], "rb");
            if (probe) { fclose(probe); chosen_img = candidates[i]; break; }
        }
    }

    bool has_disk = open_dos_image(chosen_img);
    bootdrive = has_disk ? gb_disk_image.drive : 255;

    cardputer_display_init();
    hal_hud_status("DOS / ADV86 8086",
                   has_disk ? gb_disk_image.path : "BIOS/ROM (no .img)",
                   guest_memory_512k_enabled() ? "RAM: 512K (SD-Swap)" : "RAM: 128K (Pure SRAM)",
                   "5:Save 9:Load M:Mouse [/]:Vol");

    /* Match ADV86 CardPuter86.ino exact boot sequence */
    guest_memory_clear();
    SetRAMTruco();
    bootstrapPoll();
    FuerzoParityRAM();
    hdcount = cardputer_storage_hard_drive_count();
    write86(0x475, hdcount);

    running = 1;
    reset86();

    init8253();
    init8259();
    init8237();
    cardputer_modem_init();
    initVideoPorts();
    inittiming();

    uint32_t steps = 0;
    uint32_t last_render_ms = millis();
    uint32_t last_imu_ms = last_render_ms;
    uint32_t last_hud_ms = last_render_ms;
    uint64_t last_exec = 0;
    hal_kbd_clear_hotkeys();

    while (running) {
        if (hal_kbd_hotkey_menu_pending()) {
            hal_kbd_clear_hotkeys();
            break;
        }
        exec86(turbo_mode ? 5000 : 2000);
        cardputer_modem_poll();
        timing();
        if (scrmodechange) {
            doscrmodechange();
        }
        steps++;

        /* Poll non-blocking keyboard input & Fn hotkeys */
        uint8_t ch = 0;
        if (hal_kbd_read(&ch, 1, 0) == 1) {
            if (ch == ADV_KEY_HOTKEY_MENU) break;
            if (ch == ADV_KEY_HOTKEY_JEV) {
                hal_kbd_clear_hotkeys();
                char jcmd[48];
                if (jev_run_hud_assistant(JEV_DOMAIN_DOS, jcmd, sizeof(jcmd)) && jcmd[0]) {
                    hal_kbd_inject_str(jcmd);
                    hal_kbd_inject_str("\n");
                }
            } else if (ch == ADV_KEY_HOTKEY_MOUSE) {
                s_kbd_mouse_mode = !s_kbd_mouse_mode;
                fake86_mouse_set_buttons(false, false);
            } else if (ch == ADV_KEY_HOTKEY_TURBO) {
                turbo_mode = !turbo_mode;
            } else if (ch == ADV_KEY_HOTKEY_DISK) {
                dos_hud_hotswap_floppy();
            } else if (ch == ADV_KEY_HOTKEY_SHOT) {
                char spath[80];
                bool ok = hal_screenshot_auto_sd(dos_bmp_row_cb, NULL, spath, sizeof(spath));
                hal_hud_status("DOS Screenshot", ok ? "Saved BMP!" : "Capture Failed",
                               ok ? spath : "Check microSD", "Continuing...");
            } else if (ch == ADV_KEY_HOTKEY_SAVE) {
                int slot = dos_hud_pick_save_slot(false);
                if (slot >= 0) {
                    char sp[48], msg[36];
                    dos_slot_save_path(slot, sp, sizeof(sp));
                    snprintf(msg, sizeof(msg), "Saving Slot %d (512K)...", slot);
                    hal_hud_status("DOS Save State", msg, sp, "Please wait...");
                    bool ok = rt_dos_save_state(sp);
                    snprintf(msg, sizeof(msg), ok ? "Slot %d Saved OK!" : "Slot %d Save Failed", slot);
                    hal_hud_status("DOS Save State", msg, sp, "Fn+9 to restore");
                }
            } else if (ch == ADV_KEY_HOTKEY_LOAD) {
                int slot = dos_hud_pick_save_slot(true);
                if (slot >= 0) {
                    char sp[48], msg[36];
                    dos_slot_save_path(slot, sp, sizeof(sp));
                    snprintf(msg, sizeof(msg), "Loading Slot %d...", slot);
                    hal_hud_status("DOS Load State", msg, sp, "Please wait...");
                    bool ok = rt_dos_load_state(sp);
                    snprintf(msg, sizeof(msg), ok ? "Slot %d Restored!" : "Slot %d Empty", slot);
                    hal_hud_status("DOS Load State", msg, sp, "Continuing...");
                }
            } else if (ch == ADV_KEY_HOTKEY_VOLDN || ch == ADV_KEY_HOTKEY_VOLUP) {
                int v = hal_audio_get_volume() + ((ch == ADV_KEY_HOTKEY_VOLUP) ? 10 : -10);
                hal_audio_set_volume(v);
                char vb[32];
                snprintf(vb, sizeof(vb), "ES8311 Volume: %d%%", hal_audio_get_volume());
                hal_hud_status("Audio Volume", vb, "Saved to NVS", "Fn+[: Down | Fn+]: Up");
            } else if (s_kbd_mouse_mode) {
                const int16_t step = 12;
                if (ch == ADV_KEY_UP || ch == 'w')         fake86_mouse_move(0, -step);
                else if (ch == ADV_KEY_DOWN || ch == 's')  fake86_mouse_move(0, step);
                else if (ch == ADV_KEY_LEFT || ch == 'a')  fake86_mouse_move(-step, 0);
                else if (ch == ADV_KEY_RIGHT || ch == 'd') fake86_mouse_move(step, 0);
                else if (ch == '\n' || ch == '\r') {
                    fake86_mouse_set_buttons(true, false);
                    exec86(500);
                    fake86_mouse_set_buttons(false, false);
                } else if (ch == '\b' || ch == 0x7F) {
                    fake86_mouse_set_buttons(false, true);
                    exec86(500);
                    fake86_mouse_set_buttons(false, false);
                }
            } else {
                uint8_t sc = ascii_to_xt_scancode((char)ch);
                if (sc) {
                    WriteTinyPortRAM(0x60, sc);
                    doirq(1);
                }
            }
        }

        uint32_t now = millis();
        if (hal_imu_available() && (now - last_imu_ms >= 30)) {
            int16_t dx = 0, dy = 0;
            if (hal_imu_read_tilt(&dx, &dy)) {
                fake86_mouse_move(dx, dy);
            }
            last_imu_ms = now;
        }
        if (now - last_render_ms >= 50) {
            tft_blit_scaled(vidmode >= 4);
            last_render_ms = now;
        }
        if (now - last_hud_ms >= 1000) {
            uint64_t kips = (totalexec - last_exec) / 1000ULL;
            last_exec = totalexec;
            uint32_t tot = s_cache_hits + s_cache_misses;
            uint32_t hit_pct = tot ? (uint32_t)((uint64_t)s_cache_hits * 100ULL / tot) : 100;
            int bat = hal_battery_percent();
            char l1[40], l2[40], l3[40];
            snprintf(l1, sizeof(l1), "%u kIPS | Hit:%u%% | %s",
                     (unsigned)kips, (unsigned)hit_pct, turbo_mode ? "TURBO" : "1x");
            snprintf(l2, sizeof(l2), "Vol:%d%% | Bat:%d%% | %s",
                     hal_audio_get_volume(), bat, s_kbd_mouse_mode ? "KBD-M" : "INT33");
            snprintf(l3, sizeof(l3), "5:Sav 9:Ld D:Dsk S:BMP");
            hal_hud_status("DOS / Win 1-2", l1, l2, l3);
            last_hud_ms = now;
        }

        if (max_steps > 0 && steps >= max_steps) {
            tft_blit_scaled(vidmode >= 4);
            break;
        }
#ifdef ESP_PLATFORM
        if ((steps & 7u) == 0) taskYIELD();
#endif
    }

    cardputer_speaker_mute();
    hal_wifi_modem_deinit();
    if (s_disk_fp) { fclose(s_disk_fp); s_disk_fp = NULL; }
    swap_unmount();
    return (int64_t)totalexec;
}
