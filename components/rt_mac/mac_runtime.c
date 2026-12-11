#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "mac_runtime.h"
#include "hal_adv.h"
#include "umac.h"
#include "rom.h"
#include "keymap.h"

#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "spi_flash_mmap.h"
static const char *TAG = "rt_mac";
#endif

/* ============================================================================
 * Embedded Open-Source Motorola 68000 Macintosh 128K Self-Test ROM (256 bytes)
 * Executed when /sd/mac/vMac.ROM is not present (e.g. QEMU ESP32-S3 CI test).
 * Real 68000 machine code:
 *   0x0000: Initial SSP = 0x00018000
 *   0x0004: Initial PC  = 0x00400020
 *   0x400020: MOVE.B  #$00, ($00EFE1FE).L   ; Disable ROM overlay via VIA RA
 *   0x40002A: MOVE.L  #$4D414331, ($0400).W ; Write "MAC1" signature to RAM[0x400]
 *   0x400032: LEA     ($0001A700).L, A0     ; A0 = Mac 512x342 1-bit VRAM base
 *   0x400038: MOVE.W  #$013F, D0            ; 320 longs = top 20 rows (white menu bar)
 *   0x40003C: CLR.L   (A0)+                 ; white pixels (0 = white on Mac!)
 *   0x40003E: DBRA    D0, -4                ; loop
 *   0x400042: MOVE.W  #$0A0F, D0            ; remaining rows = desktop dither pattern
 *   0x400046: MOVE.L  #$AA55AA55, (A0)+     ; classic 50% gray Mac desktop
 *   0x40004C: MOVE.L  #$55AA55AA, (A0)+
 *   0x400052: DBRA    D0, -14               ; loop
 *   0x400056: BRA.S   -2                    ; spin cleanly
 * ============================================================================ */
static const uint8_t s_mac_selftest_rom[256] = {
    /* 0x00: SSP = 0x00018000, PC = 0x00400020 */
    0x00, 0x01, 0x80, 0x00,  0x00, 0x40, 0x00, 0x20,
    0x00, 0x40, 0x00, 0x5C,  0x00, 0x40, 0x00, 0x5C,
    0x00, 0x40, 0x00, 0x5C,  0x00, 0x40, 0x00, 0x5C,
    0x00, 0x40, 0x00, 0x5C,  0x00, 0x40, 0x00, 0x5C,
    /* 0x20: MOVE.B #$10, ($00EFE7FE).L  (VIA DDRA: set bit 4 overlay pin as output) */
    0x13, 0xFC, 0x00, 0x10, 0x00, 0xEF, 0xE7, 0xFE,
    /* 0x28: MOVE.B #$00, ($00EFE3FE).L  (VIA ORA reg 1: clear bit 4 -> overlay = 0, RAM @ 0x0) */
    0x13, 0xFC, 0x00, 0x00, 0x00, 0xEF, 0xE3, 0xFE,
    /* 0x30: MOVE.L #$4D414331, ($0400).W */
    0x21, 0xFC, 0x4D, 0x41, 0x43, 0x31, 0x04, 0x00,
    /* 0x38: LEA ($0001A700).L, A0 */
    0x41, 0xF9, 0x00, 0x01, 0xA7, 0x00,
    /* 0x3E: MOVE.W #$013F, D0 */
    0x30, 0x3C, 0x01, 0x3F,
    /* 0x42: CLR.L (A0)+ ; DBRA D0, -4 */
    0x42, 0x98, 0x51, 0xC8, 0xFF, 0xFC,
    /* 0x48: MOVE.W #$0A0F, D0 */
    0x30, 0x3C, 0x0A, 0x0F,
    /* 0x4C: MOVE.L #$AA55AA55, (A0)+ ; MOVE.L #$55AA55AA, (A0)+ ; DBRA D0, -14 */
    0x20, 0xFC, 0xAA, 0x55, 0xAA, 0x55,
    0x20, 0xFC, 0x55, 0xAA, 0x55, 0xAA,
    0x51, 0xC8, 0xFF, 0xF2,
    /* 0x5C: BRA.S -2 (idle spin) */
    0x60, 0xFE,
};

/* ============================================================================
 * 512x342 1-bit Monochrome Macintosh VRAM -> 320x240 Antialiased RGB565 Blit
 * ============================================================================ */
static void mac_render_row(uint16_t y, uint16_t *out320, void *ctx)
{
    (void)ctx;
    /* Top & bottom 13-pixel dark bezel around 320x214 centered Mac screen */
    if (y < 13 || y >= 227) {
        uint16_t bg = (y == 12 || y == 227) ? ADV_COL_GRAY : ADV_COL_BLACK;
        for (int x = 0; x < 320; x++) out320[x] = bg;
        return;
    }

    const uint8_t *fb = g_shared_arena + umac_get_fb_offset();
    int sy0 = ((int)(y - 13) * 342) / 214;
    int sy1 = sy0 + 1;
    if (sy1 >= 342) sy1 = 341;
    const uint8_t *row0 = fb + sy0 * 64;
    const uint8_t *row1 = fb + sy1 * 64;

    /* 4-level grayscale palette (Mac 1-bit: 0 = white, 1 = black) */
    static const uint16_t shade[5] = {
        ADV_COL_WHITE,
        ADV_RGB565(200, 200, 200),
        ADV_RGB565(136, 136, 136),
        ADV_RGB565(68,  68,  68),
        ADV_COL_BLACK
    };

    for (int dx = 0; dx < 320; dx++) {
        int sx0 = (dx * 512) / 320;
        int sx1 = sx0 + 1;
        if (sx1 >= 512) sx1 = 511;
        int b = ((row0[sx0 >> 3] >> (7 - (sx0 & 7))) & 1) +
                ((row0[sx1 >> 3] >> (7 - (sx1 & 7))) & 1) +
                ((row1[sx0 >> 3] >> (7 - (sx0 & 7))) & 1) +
                ((row1[sx1 >> 3] >> (7 - (sx1 & 7))) & 1);
        out320[dx] = shade[b];
    }
}

static void mac_blit_screen(void)
{
    uint16_t line[320];
    for (uint16_t y = 0; y < 240; y++) {
        mac_render_row(y, line, NULL);
        hal_disp_blit_scanline(y, line);
    }
}

/* ============================================================================
 * POSIX FILE-backed Mac Floppy (.dsk) Callbacks for umac Sony PV Driver
 * ============================================================================ */
static int mac_disc_read(void *ctx, uint8_t *data, unsigned int offset, unsigned int len)
{
    FILE *fp = (FILE *)ctx;
    if (!fp) return -1;
    if (fseek(fp, (long)offset, SEEK_SET) != 0) return -1;
    return (int)fread(data, 1, len, fp);
}

static int mac_disc_write(void *ctx, uint8_t *data, unsigned int offset, unsigned int len)
{
    FILE *fp = (FILE *)ctx;
    if (!fp) return -1;
    if (fseek(fp, (long)offset, SEEK_SET) != 0) return -1;
    int r = (int)fwrite(data, 1, len, fp);
    fflush(fp);
    return r;
}

/* Map ASCII to classic Macintosh 128K key scancode */
static uint8_t ascii_to_mac_key(uint8_t ch)
{
    if (ch >= 'A' && ch <= 'Z') ch = (uint8_t)(ch - 'A' + 'a');
    switch (ch) {
        case 'a': return MKC_A; case 'b': return MKC_B; case 'c': return MKC_C; case 'd': return MKC_D;
        case 'e': return MKC_E; case 'f': return MKC_F; case 'g': return MKC_G; case 'h': return MKC_H;
        case 'i': return MKC_I; case 'j': return MKC_J; case 'k': return MKC_K; case 'l': return MKC_L;
        case 'm': return MKC_M; case 'n': return MKC_N; case 'o': return MKC_O; case 'p': return MKC_P;
        case 'q': return MKC_Q; case 'r': return MKC_R; case 's': return MKC_S; case 't': return MKC_T;
        case 'u': return MKC_U; case 'v': return MKC_V; case 'w': return MKC_W; case 'x': return MKC_X;
        case 'y': return MKC_Y; case 'z': return MKC_Z;
        case '0': return MKC_0; case '1': return MKC_1; case '2': return MKC_2; case '3': return MKC_3;
        case '4': return MKC_4; case '5': return MKC_5; case '6': return MKC_6; case '7': return MKC_7;
        case '8': return MKC_8; case '9': return MKC_9;
        case ' ': return MKC_Space;
        case '\n': case '\r': return MKC_Return;
        case '\b': case 0x7F: return MKC_BackSpace;
        case '\t': return MKC_Tab;
        case '-': return MKC_Minus; case '=': return MKC_Equal;
        case '.': return MKC_Period; case ',': return MKC_Comma; case '/': return MKC_Slash;
        case ';': return MKC_SemiColon; case '\'': return MKC_SingleQuote;
        case '[': return MKC_LeftBracket; case ']': return MKC_RightBracket;
        default:  return 0xFF;
    }
}

/* ============================================================================
 * Zero-SRAM XIP ROM Cache (uses unused 'swap' Flash partition on ESP32-S3)
 * ============================================================================ */
#ifdef ESP_PLATFORM
static uint32_t simple_crc32(const uint8_t *d, size_t n)
{
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; i++) { h ^= d[i]; h *= 16777619u; }
    return h;
}

static const uint8_t *load_mac_rom_xip(const char *rom_path, esp_partition_mmap_handle_t *out_hdl)
{
    *out_hdl = 0;
    FILE *rf = fopen(rom_path, "rb");
    if (!rf) return NULL;
    fseek(rf, 0, SEEK_END);
    long rsz = ftell(rf);
    fseek(rf, 0, SEEK_SET);
    if (rsz < 65536 || rsz > 131072) { fclose(rf); return NULL; }

    /* Temporarily use 144 KB g_shared_arena to read + patch 128 KB ROM in SRAM! */
    memset(g_shared_arena, 0, 131072);
    size_t got = fread(g_shared_arena, 1, (size_t)rsz, rf);
    fclose(rf);
    if (got < 65536) return NULL;

    rom_patch(g_shared_arena);
    uint32_t want_crc = simple_crc32(g_shared_arena, 131072);

    const esp_partition_t *part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "swap");
    if (!part || part->size < 131072 + 4096) return NULL;

    uint32_t cached_hdr[2] = { 0, 0 };
    esp_partition_read(part, 131072, cached_hdr, sizeof(cached_hdr));
    if (cached_hdr[0] != 0x4D414352u || cached_hdr[1] != want_crc) {
        ESP_LOGI(TAG, "Caching patched 128 KB Mac ROM into Flash XIP (one-time)...");
        esp_partition_erase_range(part, 0, 131072 + 4096);
        esp_partition_write(part, 0, g_shared_arena, 131072);
        cached_hdr[0] = 0x4D414352u;
        cached_hdr[1] = want_crc;
        esp_partition_write(part, 131072, cached_hdr, sizeof(cached_hdr));
    }

    const void *mapped = NULL;
    if (esp_partition_mmap(part, 0, 131072, ESP_PARTITION_MMAP_DATA, &mapped, out_hdl) != ESP_OK) {
        return NULL;
    }
    return (const uint8_t *)mapped;
}
#endif

int rt_mac_run(const char *dsk_path, uint32_t max_frames)
{
    hal_kbd_clear_hotkeys();
    hal_disp_clear(ADV_COL_BLACK);

    const uint8_t *rom_ptr = NULL;
    bool using_real_rom = false;
#ifdef ESP_PLATFORM
    esp_partition_mmap_handle_t mmap_hdl = 0;
    rom_ptr = load_mac_rom_xip("/sd/mac/vMac.ROM", &mmap_hdl);
    if (!rom_ptr) rom_ptr = load_mac_rom_xip("/sd/mac/mac128k.rom", &mmap_hdl);
    using_real_rom = (rom_ptr != NULL);
#else
    uint8_t *host_rom = NULL;
    FILE *rf = fopen("/sd/mac/vMac.ROM", "rb");
    if (rf) {
        host_rom = (uint8_t *)calloc(1, 131072);
        if (host_rom && fread(host_rom, 1, 131072, rf) >= 65536) {
            rom_patch(host_rom);
            rom_ptr = host_rom;
            using_real_rom = true;
        }
        fclose(rf);
    }
#endif

    if (!rom_ptr) {
        rom_ptr = s_mac_selftest_rom;
    }

    /* Clear 128 KB Macintosh RAM in g_shared_arena */
    memset(g_shared_arena, 0, 128 * 1024);

    FILE *dsk_fp = NULL;
    disc_descr_t discs[DISC_NUM_DRIVES];
    memset(discs, 0, sizeof(discs));
    if (dsk_path && dsk_path[0]) {
        dsk_fp = fopen(dsk_path, "r+b");
        if (!dsk_fp) dsk_fp = fopen(dsk_path, "rb");
        if (dsk_fp) {
            fseek(dsk_fp, 0, SEEK_END);
            long dsz = ftell(dsk_fp);
            fseek(dsk_fp, 0, SEEK_SET);
            discs[0].size = (unsigned int)dsz;
            discs[0].read_only = 0;
            discs[0].op_ctx = dsk_fp;
            discs[0].op_read = mac_disc_read;
            discs[0].op_write = mac_disc_write;
        }
    }

    umac_init(g_shared_arena, (void *)rom_ptr, discs);
    hal_hud_status("Macintosh 128K",
                   using_real_rom ? "68000 | Mac ROM XIP" : "68000 Self-Test ROM",
                   dsk_fp ? "Floppy: Mounted" : "Drop /sd/mac/vMac.ROM",
                   "Fn+M:Mouse Fn+Esc:Menu");

#ifdef ESP_PLATFORM
    ESP_LOGI(TAG, "Macintosh 128K started (68000, 128 KB arena, %s)",
             using_real_rom ? "real Mac ROM XIP" : "embedded 68000 self-test ROM");
#endif

    int frames = 0;
    bool kbd_mouse = false;
    uint64_t last_render_us = hal_time_us();
    uint64_t last_1hz_us = last_render_us;

    while (!hal_kbd_hotkey_menu_pending()) {
        umac_loop();
        umac_vsync_event();
        frames++;

        uint64_t now = hal_time_us();
        if (now - last_1hz_us >= 1000000ULL) {
            umac_1hz_event();
            last_1hz_us = now;
        }

        /* Poll BMI270 IMU tilt-mouse */
        if (hal_imu_available()) {
            int16_t dx = 0, dy = 0;
            if (hal_imu_read_tilt(&dx, &dy) && (dx || dy)) {
                umac_mouse(dx, -dy, 0);
            }
        }

        /* Poll keyboard */
        uint8_t ch = 0;
        while (hal_kbd_read(&ch, 1, 0) > 0) {
            if (ch == ADV_KEY_HOTKEY_MENU) break;
            if (ch == ADV_KEY_HOTKEY_MOUSE) {
                kbd_mouse = !kbd_mouse;
                hal_hud_status("Macintosh 128K",
                               kbd_mouse ? "KBD Mouse: ON" : "KBD Mouse: OFF",
                               "WASD/Arrows + Enter", "Fn+M:Toggle Fn+Esc:Menu");
            } else if (ch == ADV_KEY_HOTKEY_SHOT) {
                char spath[80];
                bool ok = hal_screenshot_auto_sd(mac_render_row, NULL, spath, sizeof(spath));
                hal_hud_status("Mac Screenshot", ok ? "Saved BMP!" : "Capture Failed",
                               ok ? spath : "Check microSD", "Continuing...");
            } else if (kbd_mouse) {
                if (ch == ADV_KEY_UP || ch == 'w')         umac_mouse(0, 8, 0);
                else if (ch == ADV_KEY_DOWN || ch == 's')  umac_mouse(0, -8, 0);
                else if (ch == ADV_KEY_LEFT || ch == 'a')  umac_mouse(-8, 0, 0);
                else if (ch == ADV_KEY_RIGHT || ch == 'd') umac_mouse(8, 0, 0);
                else if (ch == '\n' || ch == '\r') {
                    umac_mouse(0, 0, 1);
                    umac_loop();
                    umac_mouse(0, 0, 0);
                }
            } else {
                uint8_t sc = ascii_to_mac_key(ch);
                if (sc != 0xFF) {
                    umac_kbd_event(sc, 1);
                    umac_loop();
                    umac_kbd_event(sc, 0);
                }
            }
        }

        if (now - last_render_us >= 50000ULL || (max_frames > 0 && frames >= (int)max_frames)) {
            mac_blit_screen();
            if (!using_real_rom) {
                hal_disp_draw_text(22, 2, "Macintosh 128K (68000) - Drop /sd/mac/vMac.ROM", ADV_COL_WHITE, ADV_COL_BLACK);
            }
            last_render_us = now;
        }

        if (max_frames > 0 && frames >= (int)max_frames) break;
#ifdef ESP_PLATFORM
        if ((frames & 3) == 0) taskYIELD();
#endif
    }

    if (!using_real_rom) {
        uint32_t sig = ((uint32_t)g_shared_arena[0x400] << 24) |
                       ((uint32_t)g_shared_arena[0x401] << 16) |
                       ((uint32_t)g_shared_arena[0x402] << 8)  |
                       ((uint32_t)g_shared_arena[0x403]);
        printf("[MAC] 68000 Self-Test: frames=%d RAM[0x400]=0x%08X ('%.4s')\n",
               frames, (unsigned)sig, (const char *)(g_shared_arena + 0x400));
        fflush(stdout);
    }

    if (dsk_fp) fclose(dsk_fp);
#ifdef ESP_PLATFORM
    if (mmap_hdl) esp_partition_munmap(mmap_hdl);
#else
    if (host_rom) free(host_rom);
#endif
    return frames;
}
