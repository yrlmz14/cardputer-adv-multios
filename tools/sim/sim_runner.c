#include <stdio.h>
#include <string.h>
#include "hal_adv.h"
#include "jev_engine.h"
#include "dos_runtime.h"
#include "linux_runtime.h"
#include "win32_runtime.h"

static void render_launcher_screen(void)
{
    hal_disp_clear(ADV_COL_BLACK);
    hal_disp_fill_rect(0, 0, ADV_LCD_W, 24, ADV_COL_BLUE);
    hal_disp_draw_text(8, 8, "Cardputer ADV Multi-OS  [Waveshare 2.4\" 320x240]", ADV_COL_WHITE, ADV_COL_BLUE);
    hal_disp_fill_rect(8, 32, 304, 140, ADV_COL_NAVY);
    hal_disp_draw_text(16, 42,  "[1] DOS / Win 1.01 & 2.03  (ADV86 512K Swap)", ADV_COL_YELLOW, ADV_COL_NAVY);
    hal_disp_draw_text(16, 60,  "[2] Linux i386 HLE Shell   (mini_sh.elf XIP)", ADV_COL_GREEN,  ADV_COL_NAVY);
    hal_disp_draw_text(16, 78,  "[3] Win32 HLE: ApiSet Test (test_apiset.exe)", ADV_COL_CYAN,   ADV_COL_NAVY);
    hal_disp_draw_text(16, 96,  "[4] Win32 HLE: Win7 Test   (test_win7.exe)",   ADV_COL_CYAN,   ADV_COL_NAVY);
    hal_disp_draw_text(16, 114, "[5] Jev System-1 Command AI (DOS/Linux/OS)",   ADV_COL_WHITE,  ADV_COL_NAVY);
    hal_disp_draw_text(16, 132, "[6] Display / Pin / SRAM Diagnostics",          ADV_COL_GRAY,   ADV_COL_NAVY);
    hal_disp_draw_text(16, 150, "[7] Reboot to M5Launcher",                      ADV_COL_RED,    ADV_COL_NAVY);
    char info[64];
    snprintf(info, sizeof(info), "Free SRAM: %u KB | Jev: %u KB Flash | SD: OK",
             (unsigned)(hal_adv_free_sram() / 1024),
             (unsigned)(jev_model_flash_bytes() / 1024));
    hal_disp_draw_text(8, 184, info, ADV_COL_GREEN, ADV_COL_BLACK);
    hal_disp_draw_text(8, 200, "ILI9341 SPI3: CS=5 DC=6 RST=3 BL=4 (40MHz)", ADV_COL_GRAY, ADV_COL_BLACK);
    hal_disp_fill_rect(0, 220, ADV_LCD_W, 20, ADV_COL_DKGRAY);
    hal_disp_draw_text(8, 226, "Press 1-7 + Enter (or Fn+J for Jev AI)", ADV_COL_YELLOW, ADV_COL_DKGRAY);
    hal_hud_status("Boot Launcher", "1:DOS  2:Linux  3/4:Win32", "5:Jev Command Chooser", "6:Diag 7:M5Launcher");
}

static void render_jev_screen(const char *query, jev_domain_t dom, const char *dom_name)
{
    jev_choice_t top[3];
    uint64_t t0 = hal_time_us();
    int n = jev_decide(dom, query, top, 3);
    uint64_t dt_us = hal_time_us() - t0;

    hal_disp_clear(ADV_COL_BLACK);
    hal_disp_fill_rect(0, 0, ADV_LCD_W, 22, ADV_COL_NAVY);
    hal_disp_draw_text(8, 7, "Jev System-1 Command Chooser (INT8 Single-Pass)", ADV_COL_YELLOW, ADV_COL_NAVY);
    hal_disp_fill_rect(8, 34, 304, 158, ADV_COL_NAVY);
    char hdr[64];
    snprintf(hdr, sizeof(hdr), "[%s] Query: \"%s\" (%u us)", dom_name, query, (unsigned)dt_us);
    hal_disp_draw_text(14, 44, hdr, ADV_COL_YELLOW, ADV_COL_NAVY);

    char hud[3][40] = { "", "", "" };
    for (int i = 0; i < n; i++) {
        int pct = (int)(top[i].prob * 100.0f + 0.5f);
        char row[64];
        snprintf(row, sizeof(row), "%d) %-8s %3d%%  %.24s", i + 1, top[i].cmd, pct, top[i].desc);
        hal_disp_draw_text(14, 68 + i * 34, row, (i == 0) ? ADV_COL_GREEN : ADV_COL_WHITE, ADV_COL_NAVY);
        int bar_w = (int)(top[i].prob * 260.0f);
        if (bar_w < 2) bar_w = 2;
        hal_disp_fill_rect(14, 82 + i * 34, 260, 8, ADV_COL_DKGRAY);
        hal_disp_fill_rect(14, 82 + i * 34, bar_w, 8, (i == 0) ? ADV_COL_GREEN : ADV_COL_CYAN);
        snprintf(hud[i], sizeof(hud[i]), "%d:%-7s %2d%%", i + 1, top[i].cmd, pct);
    }
    hal_disp_fill_rect(0, 220, ADV_LCD_W, 20, ADV_COL_DKGRAY);
    hal_disp_draw_text(8, 226, "Enter: Inject #1 | 1/2/3: Pick | Esc: Cancel", ADV_COL_CYAN, ADV_COL_DKGRAY);
    hal_hud_status("Jev Command AI", hud[0], hud[1], hud[2]);
}

int main(void)
{
    hal_adv_init();

    /* 1. Multi-OS Launcher + Secondary HUD */
    render_launcher_screen();
    hal_sim_save_png("tools/sim/screen_1_launcher.ppm", "tools/sim/hud_1_launcher.ppm");

    /* 2. Jev System-1 Command Chooser (real INT8 inference) */
    render_jev_screen("show files", JEV_DOMAIN_DOS, "DOS");
    hal_sim_save_png("tools/sim/screen_2_jev.ppm", "tools/sim/hud_2_jev.ppm");

    /* 3. Linux i386 HLE v2 running real mini_sh.elf */
    hal_kbd_inject_str("uname\necho Hello from Cardputer ADV 320x240!\nmem\nuptime\nexit\n");
    int lnx_rc = rt_linux_run(NULL);
    printf("[SIM] Linux HLE v2 rc=%d\n", lnx_rc);
    hal_sim_save_png("tools/sim/screen_3_linux.ppm", NULL);

    /* 4. Win32 HLE running real test_apiset.exe on 0-PSRAM segmented MMU */
    int win_rc = rt_win32_run(NULL, 0);
    printf("[SIM] Win32 HLE (test_apiset.exe) rc=%d\n", win_rc);
    hal_sim_save_png("tools/sim/screen_4_win32.ppm", NULL);

    /* 5. Win32 HLE running real MinGW-compiled 320x240 GDI/User32 GUI Demo */
    int gui_rc = rt_win32_run(NULL, 2);
    printf("[SIM] Win32 HLE (win32_gui_demo.exe) rc=%d\n", gui_rc);
    hal_sim_save_png("tools/sim/screen_6_win32_gui.ppm", NULL);

    /* 6. Win32 HLE running real interactive Win32 Calculator (24*3=72) */
    hal_kbd_inject_str("24*3=q");
    int calc_rc = rt_win32_run(NULL, 3);
    printf("[SIM] Win32 HLE (win32_calc.exe) rc=%d\n", calc_rc);
    hal_sim_save_png("tools/sim/screen_7_win32_calc.ppm", NULL);

    /* 7. DOS ADV86 running real 8086 core */
    int64_t dos_insns = rt_dos_run(NULL, 40);
    printf("[SIM] DOS ADV86 insns=%lld\n", (long long)dos_insns);
    hal_sim_save_png("tools/sim/screen_5_dos.ppm", NULL);

    return (lnx_rc == 0 && win_rc == 200 && gui_rc == 0 && calc_rc == 72 && dos_insns > 0) ? 0 : 1;
}
