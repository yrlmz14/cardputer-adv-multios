#include "hle.h"
#include "memory.h"
#include "cpu.h"
#include "hal_adv.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Convert Win32 COLORREF (0x00BBGGRR) to RGB565 */
static uint16_t colorref_to_rgb565(uint32_t cr)
{
    uint8_t r = (uint8_t)(cr & 0xFF);
    uint8_t g = (uint8_t)((cr >> 8) & 0xFF);
    uint8_t b = (uint8_t)((cr >> 16) & 0xFF);
    return ADV_RGB565(r, g, b);
}

#define MAX_GDI_BRUSHES 16
static uint16_t s_brushes[MAX_GDI_BRUSHES];
static int      s_brush_cnt = 0;
static uint16_t s_text_fg = ADV_COL_BLACK;
static uint16_t s_text_bg = ADV_RGB565(192, 192, 192);

static uint32_t hle_CreateSolidBrush(struct CPUState *cpu, uint32_t *args)
{
    (void)cpu;
    if (s_brush_cnt >= MAX_GDI_BRUSHES) s_brush_cnt = 0;
    int id = s_brush_cnt++;
    s_brushes[id] = colorref_to_rgb565(args[0]);
    return (uint32_t)(0xB000 + id);
}

static uint16_t brush_color(uint32_t hbr)
{
    if (hbr >= 0xB000 && hbr < (uint32_t)(0xB000 + MAX_GDI_BRUSHES)) {
        return s_brushes[hbr - 0xB000];
    }
    return ADV_RGB565(192, 192, 192);
}

static uint32_t hle_SetTextColor(struct CPUState *cpu, uint32_t *args)
{
    (void)cpu;
    s_text_fg = colorref_to_rgb565(args[1]);
    return args[1];
}

static uint32_t hle_SetBkColor(struct CPUState *cpu, uint32_t *args)
{
    (void)cpu;
    s_text_bg = colorref_to_rgb565(args[1]);
    return args[1];
}

static uint32_t hle_TextOutA(struct CPUState *cpu, uint32_t *args)
{
    (void)cpu;
    int x = (int)args[1];
    int y = (int)args[2];
    const char *s = (const char *)mem_to_host(args[3]);
    int len = (int)args[4];
    if (!s || len <= 0) return 0;
    char tmp[64];
    if (len >= (int)sizeof(tmp)) len = (int)sizeof(tmp) - 1;
    memcpy(tmp, s, (size_t)len);
    tmp[len] = '\0';
    hal_disp_draw_text(x, y, tmp, s_text_fg, s_text_bg);
    return 1;
}

static uint32_t hle_SetPixel(struct CPUState *cpu, uint32_t *args)
{
    (void)cpu;
    hal_disp_draw_pixel((int)args[1], (int)args[2], colorref_to_rgb565(args[3]));
    return args[3];
}

static uint32_t hle_FillRect(struct CPUState *cpu, uint32_t *args)
{
    (void)cpu;
    uint32_t rc_va = args[1];
    uint32_t hbr   = args[2];
    int left   = (int)mem_read_u32(rc_va + 0);
    int top    = (int)mem_read_u32(rc_va + 4);
    int right  = (int)mem_read_u32(rc_va + 8);
    int bottom = (int)mem_read_u32(rc_va + 12);
    hal_disp_fill_rect(left, top, right - left, bottom - top, brush_color(hbr));
    return 1;
}

static uint32_t hle_GetDC(struct CPUState *cpu, uint32_t *args)
{
    (void)cpu; (void)args;
    return 0xDC0001;
}

static uint32_t hle_ReleaseDC(struct CPUState *cpu, uint32_t *args)
{
    (void)cpu; (void)args;
    return 1;
}

static uint32_t hle_DeleteObject(struct CPUState *cpu, uint32_t *args)
{
    (void)cpu; (void)args;
    return 1;
}

static uint32_t hle_CreateWindowExA(struct CPUState *cpu, uint32_t *args)
{
    (void)cpu;
    const char *title = (const char *)mem_to_host(args[2]);
    int x = (int)args[4];
    int y = (int)args[5];
    int w = (int)args[6];
    int h = (int)args[7];
    if (w <= 0 || w > ADV_LCD_W) w = ADV_LCD_W;
    if (h <= 0 || h > ADV_LCD_H) h = ADV_LCD_H;
    if (x < 0 || x >= ADV_LCD_W) x = 0;
    if (y < 0 || y >= ADV_LCD_H) y = 0;

    /* Classic Win32 desktop background + 3D window frame + blue title bar */
    uint16_t win_bg   = ADV_RGB565(192, 192, 192);
    uint16_t win_dark = ADV_RGB565(64,  64,  64);
    uint16_t win_blue = ADV_RGB565(0,   0,   128);
    hal_disp_clear(ADV_RGB565(0, 128, 128)); /* Classic Win95 Teal desktop */
    hal_disp_fill_rect(x, y, w, h, win_bg);
    hal_disp_fill_rect(x, y, w, 1, ADV_COL_WHITE);
    hal_disp_fill_rect(x, y, 1, h, ADV_COL_WHITE);
    hal_disp_fill_rect(x, y + h - 1, w, 1, win_dark);
    hal_disp_fill_rect(x + w - 1, y, 1, h, win_dark);
    hal_disp_fill_rect(x + 2, y + 2, w - 4, 16, win_blue);
    hal_disp_draw_text(x + 6, y + 6, title ? title : "Win32 App", ADV_COL_WHITE, win_blue);
    /* Close [X] button */
    hal_disp_fill_rect(x + w - 16, y + 4, 12, 12, win_bg);
    hal_disp_draw_text(x + w - 13, y + 6, "X", ADV_COL_BLACK, win_bg);

    printf("[WIN32-GUI] CreateWindowExA('%s', %d,%d %dx%d)\n", title ? title : "", x, y, w, h);
    fflush(stdout);
    return 0x50001;
}

static uint32_t hle_MessageBoxA(struct CPUState *cpu, uint32_t *args)
{
    (void)cpu;
    const char *text    = (const char *)mem_to_host(args[1]);
    const char *caption = (const char *)mem_to_host(args[2]);
    uint16_t win_bg   = ADV_RGB565(192, 192, 192);
    uint16_t win_blue = ADV_RGB565(0,   0,   128);
    int x = 36, y = 78, w = 248, h = 84;
    hal_disp_fill_rect(x + 3, y + 3, w, h, ADV_COL_BLACK); /* drop shadow */
    hal_disp_fill_rect(x, y, w, h, win_bg);
    hal_disp_fill_rect(x + 2, y + 2, w - 4, 16, win_blue);
    hal_disp_draw_text(x + 6, y + 6, caption ? caption : "Message", ADV_COL_WHITE, win_blue);
    hal_disp_draw_text(x + 10, y + 28, text ? text : "", ADV_COL_BLACK, win_bg);
    /* [ OK ] button */
    hal_disp_fill_rect(x + 94, y + 54, 60, 18, ADV_RGB565(212, 208, 200));
    hal_disp_fill_rect(x + 94, y + 54, 60, 1, ADV_COL_WHITE);
    hal_disp_fill_rect(x + 94, y + 71, 60, 1, ADV_COL_BLACK);
    hal_disp_draw_text(x + 112, y + 59, "OK", ADV_COL_BLACK, ADV_RGB565(212, 208, 200));

    printf("[WIN32-GUI] MessageBoxA('%s': '%s') -> IDOK\n",
           caption ? caption : "", text ? text : "");
    fflush(stdout);
    return 1; /* IDOK */
}

static bool s_quit_posted = false;

static uint32_t hle_Rectangle(struct CPUState *cpu, uint32_t *args)
{
    (void)cpu;
    int l = (int)args[1], t = (int)args[2], r = (int)args[3], b = (int)args[4];
    int w = r - l, h = b - t;
    if (w <= 0 || h <= 0) return 0;
    hal_disp_fill_rect(l, t, w, h, s_text_bg);
    hal_disp_fill_rect(l, t, w, 1, ADV_COL_BLACK);
    hal_disp_fill_rect(l, b - 1, w, 1, ADV_COL_BLACK);
    hal_disp_fill_rect(l, t, 1, h, ADV_COL_BLACK);
    hal_disp_fill_rect(r - 1, t, 1, h, ADV_COL_BLACK);
    return 1;
}

static uint32_t hle_Ellipse(struct CPUState *cpu, uint32_t *args)
{
    (void)cpu;
    int l = (int)args[1], t = (int)args[2], r = (int)args[3], b = (int)args[4];
    int cx = (l + r) / 2, cy = (t + b) / 2;
    int rx = (r - l) / 2, ry = (b - t) / 2;
    if (rx <= 0 || ry <= 0) return 0;
    int rx2 = rx * rx, ry2 = ry * ry;
    for (int y = -ry; y <= ry; y++) {
        for (int x = -rx; x <= rx; x++) {
            int v = x * x * ry2 + y * y * rx2;
            if (v <= rx2 * ry2) {
                bool edge = ((abs(x) + 1) * (abs(x) + 1) * ry2 + (abs(y) + 1) * (abs(y) + 1) * rx2) > rx2 * ry2;
                hal_disp_draw_pixel(cx + x, cy + y, edge ? ADV_COL_BLACK : s_text_bg);
            }
        }
    }
    return 1;
}

static uint32_t hle_PostQuitMessage(struct CPUState *cpu, uint32_t *args)
{
    (void)cpu; (void)args;
    s_quit_posted = true;
    return 0;
}

static uint32_t hle_GetMessageA(struct CPUState *cpu, uint32_t *args)
{
    (void)cpu;
    uint32_t msg_va = args[0];
    uint32_t hwnd   = args[1];
    if (s_quit_posted) {
        s_quit_posted = false;
        if (msg_va) mem_write_u32(msg_va + 4, 0x0012); /* WM_QUIT */
        return 0;
    }
    uint8_t ch = 0;
    while (hal_kbd_read(&ch, 1, 50) != 1) {
        if (hal_kbd_hotkey_menu_pending()) {
            hal_kbd_clear_hotkeys();
            ch = 27; /* Esc -> quit */
            break;
        }
    }
    if (ch == 27 || ch == ADV_KEY_HOTKEY_MENU) {
        if (msg_va) {
            mem_write_u32(msg_va + 0, hwnd);
            mem_write_u32(msg_va + 4, 0x0012); /* WM_QUIT */
            mem_write_u32(msg_va + 8, 0);
            mem_write_u32(msg_va + 12, 0);
        }
        return 0;
    }
    if (msg_va) {
        mem_write_u32(msg_va + 0, hwnd ? hwnd : 0x50001);
        mem_write_u32(msg_va + 4, 0x0102); /* WM_CHAR */
        mem_write_u32(msg_va + 8, (uint32_t)ch);
        mem_write_u32(msg_va + 12, 1);
        mem_write_u32(msg_va + 16, (uint32_t)(hal_time_us() / 1000ULL));
        mem_write_u32(msg_va + 20, 160);
        mem_write_u32(msg_va + 24, 120);
    }
    return 1;
}

static uint32_t hle_TranslateMessage(struct CPUState *cpu, uint32_t *args) { (void)cpu; (void)args; return 1; }
static uint32_t hle_DispatchMessageA(struct CPUState *cpu, uint32_t *args) { (void)cpu; (void)args; return 0; }

void register_gdi_adv_apis(void)
{
    s_quit_posted = false;
    hle_register("gdi32.dll",  "CreateSolidBrush", 0, hle_CreateSolidBrush, 1, false);
    hle_register("gdi32.dll",  "SetTextColor",     0, hle_SetTextColor,     2, false);
    hle_register("gdi32.dll",  "SetBkColor",       0, hle_SetBkColor,       2, false);
    hle_register("gdi32.dll",  "TextOutA",         0, hle_TextOutA,         5, false);
    hle_register("gdi32.dll",  "SetPixel",         0, hle_SetPixel,         4, false);
    hle_register("gdi32.dll",  "Rectangle",        0, hle_Rectangle,        5, false);
    hle_register("gdi32.dll",  "Ellipse",          0, hle_Ellipse,          5, false);
    hle_register("gdi32.dll",  "DeleteObject",     0, hle_DeleteObject,     1, false);
    hle_register("user32.dll", "FillRect",         0, hle_FillRect,         3, false);
    hle_register("user32.dll", "GetDC",            0, hle_GetDC,            1, false);
    hle_register("user32.dll", "ReleaseDC",        0, hle_ReleaseDC,        2, false);
    hle_register("user32.dll", "CreateWindowExA",  0, hle_CreateWindowExA, 12, false);
    hle_register("user32.dll", "MessageBoxA",      0, hle_MessageBoxA,      4, false);
    hle_register("user32.dll", "GetMessageA",      0, hle_GetMessageA,      4, false);
    hle_register("user32.dll", "TranslateMessage", 0, hle_TranslateMessage, 1, false);
    hle_register("user32.dll", "DispatchMessageA", 0, hle_DispatchMessageA, 1, false);
    hle_register("user32.dll", "PostQuitMessage",  0, hle_PostQuitMessage,  1, false);
}
