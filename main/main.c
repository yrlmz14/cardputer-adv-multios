#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "hal_adv.h"
#include "jev_engine.h"
#include "dos_runtime.h"
#include "linux_runtime.h"
#include "win32_runtime.h"
#include "unix_runtime.h"
#include "mac_runtime.h"
#include "sd_browser.h"

#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_system.h"
#include "esp_log.h"
static const char *TAG = "multios_main";
#endif

static void draw_launcher_menu(void)
{
    hal_disp_clear(ADV_COL_BLACK);
    hal_disp_fill_rect(0, 0, ADV_LCD_W, 24, ADV_COL_BLUE);
    hal_disp_draw_text(8, 8, "Cardputer ADV Multi-OS  [Waveshare 2.4\" 320x240]", ADV_COL_WHITE, ADV_COL_BLUE);

    hal_disp_fill_rect(8, 28, 304, 152, ADV_COL_NAVY);
    hal_disp_draw_text(14, 33,  "[1] DOS / Win 1.01 & 2.03 (ADV86 + SD .img)",  ADV_COL_YELLOW, ADV_COL_NAVY);
    hal_disp_draw_text(14, 49,  "[2] Linux i386 HLE v2     (mini_sh + SD .elf)", ADV_COL_GREEN,  ADV_COL_NAVY);
    hal_disp_draw_text(14, 65,  "[3] Win32 GUI: Demo (3) / Calc (3c)",           ADV_COL_CYAN,   ADV_COL_NAVY);
    hal_disp_draw_text(14, 81,  "[4] Win32 HLE: ApiSet/Win7 (/sd/win32/.exe)",  ADV_COL_CYAN,   ADV_COL_NAVY);
    hal_disp_draw_text(14, 97,  "[5] Jev System-1 v2 AI    (Auto/Teach Macro)", ADV_COL_WHITE,  ADV_COL_NAVY);
    hal_disp_draw_text(14, 113, "[6] Display/WiFi/Telnet/NVS Diagnostics",      ADV_COL_GRAY,   ADV_COL_NAVY);
    hal_disp_draw_text(14, 129, "[7] UNIX V6 (PDP-11/40 + KT11 /sd/unix/.rk)",  ADV_COL_GREEN,  ADV_COL_NAVY);
    hal_disp_draw_text(14, 145, "[8] Macintosh 128K (68000 /sd/mac/vMac.ROM)",  ADV_COL_YELLOW, ADV_COL_NAVY);
    hal_disp_draw_text(14, 161, "[9] Reboot to M5Launcher",                     ADV_COL_RED,    ADV_COL_NAVY);

    const adv_display_cfg_t *cfg = hal_adv_display_cfg();
    int bat = hal_battery_percent();
    char info[64];
    if (bat >= 0) {
        snprintf(info, sizeof(info), "RAM:%uK | Jev:%uK | Bat:%d%% | IMU:%s | SD:%s",
                 (unsigned)(hal_adv_free_sram() / 1024),
                 (unsigned)(jev_model_flash_bytes() / 1024),
                 bat, hal_imu_available() ? "OK" : "--",
                 hal_adv_sd_mounted() ? "OK" : "--");
    } else {
        snprintf(info, sizeof(info), "RAM:%uK | Jev:%uK | Bat:USB | IMU:%s | SD:%s",
                 (unsigned)(hal_adv_free_sram() / 1024),
                 (unsigned)(jev_model_flash_bytes() / 1024),
                 hal_imu_available() ? "OK" : "--",
                 hal_adv_sd_mounted() ? "OK" : "--");
    }
    hal_disp_draw_text(8, 186, info, ADV_COL_GREEN, ADV_COL_BLACK);

    snprintf(info, sizeof(info), "ILI9341 SPI3: CS=%d DC=%d RST=%d BL=%d rot=%d",
             cfg->cs_pin, cfg->dc_pin, cfg->rst_pin, cfg->bl_pin, cfg->rotation);
    hal_disp_draw_text(8, 202, info, ADV_COL_GRAY, ADV_COL_BLACK);

    hal_disp_fill_rect(0, 220, ADV_LCD_W, 20, ADV_COL_DKGRAY);
    hal_disp_draw_text(8, 226, "1-9 + Enter | Fn+J: Jev | Fn+S: BMP | Esc:Menu", ADV_COL_YELLOW, ADV_COL_DKGRAY);

    hal_hud_status("Boot Launcher",
                   "1:DOS 2:Lnx 3:GUI 4:Win32",
                   "5:Jev 6:Diag 7:UNIX 8:Mac",
                   "9:Reboot | Fn+S:BMP");

    printf("\n=== Cardputer ADV Multi-OS Launcher ===\n");
    printf("Free Internal SRAM: %u bytes | Jev Flash: %u bytes | SD: %s | IMU: %s\n",
           (unsigned)hal_adv_free_sram(), (unsigned)jev_model_flash_bytes(),
           hal_adv_sd_mounted() ? "mounted" : "none",
           hal_imu_available() ? "BMI270" : "none");
    printf("Select [1=DOS, 1t=DOS-Test, 2=Linux, 3=Win32-GUI, 3c=Calc, 4=Win32, 5=Jev, 6=Diag, 7=UNIX-V6, 8=Mac-128K, 9=Reboot]: ");
    fflush(stdout);
}

static void run_jev_interactive(void)
{
    hal_disp_clear(ADV_COL_BLACK);
    hal_disp_fill_rect(0, 0, ADV_LCD_W, 22, ADV_COL_NAVY);
    hal_disp_draw_text(8, 7, "Jev System-1 v2 Command Chooser (INT8 Auto)", ADV_COL_YELLOW, ADV_COL_NAVY);

    hal_disp_draw_text(8, 32, "Domain: [a] Auto [d] DOS [l] Linux [m] Teach", ADV_COL_CYAN, ADV_COL_BLACK);
    printf("\n[JEV] Choose domain (a=Auto, d=DOS/Win, l=Linux, o=OS-Route, m=Teach-Macro): ");
    fflush(stdout);

    char dom_line[16];
    hal_kbd_readline(dom_line, sizeof(dom_line), false);
    if (dom_line[0] == 'm' || dom_line[0] == 'M') {
        printf("[JEV-MACRO] Enter 'intent=COMMAND' (e.g. 'my game=DIGGER'): ");
        fflush(stdout);
        hal_disp_draw_text(8, 52, "Type: intent=COMMAND + Enter", ADV_COL_YELLOW, ADV_COL_BLACK);
        char rule[96];
        if (hal_kbd_readline(rule, sizeof(rule), false) > 0) {
            char *eq = strchr(rule, '=');
            if (eq && eq > rule && eq[1]) {
                *eq = '\0';
                bool ok = jev_add_custom_rule(rule, eq + 1);
                printf("[JEV-MACRO] Saved: %s ('%s' => '%s')\n", ok ? "OK" : "FAIL", rule, eq + 1);
                fflush(stdout);
            }
        }
        return;
    }
    jev_domain_t dom = JEV_DOMAIN_AUTO;
    const char *dom_name = "Auto";
    if (dom_line[0] == 'd' || dom_line[0] == 'D') { dom = JEV_DOMAIN_DOS; dom_name = "DOS"; }
    else if (dom_line[0] == 'l' || dom_line[0] == 'L') { dom = JEV_DOMAIN_LINUX; dom_name = "Linux"; }
    else if (dom_line[0] == 'o' || dom_line[0] == 'O') { dom = JEV_DOMAIN_OS_ROUTE; dom_name = "OS-Route"; }

    char prompt[64];
    snprintf(prompt, sizeof(prompt), "Describe %s intent (e.g. 'open excel'):", dom_name);
    hal_disp_draw_text(8, 52, prompt, ADV_COL_WHITE, ADV_COL_BLACK);
    printf("[JEV:%s] Query: ", dom_name);
    fflush(stdout);

    char query[96];
    hal_kbd_readline(query, sizeof(query), false);

    jev_choice_t top[3];
    uint64_t t0 = hal_time_us();
    int n = jev_decide(dom, query, top, 3);
    uint64_t dt_us = hal_time_us() - t0;

    hal_disp_fill_rect(8, 72, 304, 128, ADV_COL_NAVY);
    char hdr[128];
    snprintf(hdr, sizeof(hdr), "Query: \"%.32s\" (%u us)", query, (unsigned)dt_us);
    hal_disp_draw_text(14, 80, hdr, ADV_COL_YELLOW, ADV_COL_NAVY);

    printf("[JEV:%s] Result in %u us:\n", dom_name, (unsigned)dt_us);
    char hud_lines[3][40] = { "", "", "" };
    for (int i = 0; i < n; i++) {
        int pct = (int)(top[i].prob * 100.0f + 0.5f);
        char row[64];
        snprintf(row, sizeof(row), "%d) %-8s %3d%%  %.24s", i + 1, top[i].cmd, pct, top[i].desc);
        hal_disp_draw_text(14, 102 + i * 28, row, (i == 0) ? ADV_COL_GREEN : ADV_COL_WHITE, ADV_COL_NAVY);

        int bar_w = (int)(top[i].prob * 260.0f);
        if (bar_w < 2) bar_w = 2;
        hal_disp_fill_rect(14, 114 + i * 28, 260, 6, ADV_COL_DKGRAY);
        hal_disp_fill_rect(14, 114 + i * 28, bar_w, 6, (i == 0) ? ADV_COL_GREEN : ADV_COL_CYAN);

        snprintf(hud_lines[i], sizeof(hud_lines[i]), "%d:%-7s %2d%%", i + 1, top[i].cmd, pct);
        printf("  #%d: %-8s (%3d%%) - %s\n", i + 1, top[i].cmd, pct, top[i].desc);
    }
    fflush(stdout);

    hal_hud_status("Jev Command AI", hud_lines[0], hud_lines[1], hud_lines[2]);
    hal_disp_draw_text(8, 214, "Press Enter to return to menu...", ADV_COL_GRAY, ADV_COL_BLACK);
    char dummy[8];
    hal_kbd_readline(dummy, sizeof(dummy), false);
}

static void run_diagnostics_and_pin_cfg(void)
{
    hal_disp_clear(ADV_COL_BLACK);
    const uint16_t bars[8] = {
        ADV_COL_WHITE, ADV_COL_YELLOW, ADV_COL_CYAN, ADV_COL_GREEN,
        ADV_RGB565(255, 0, 255), ADV_COL_RED, ADV_COL_BLUE, ADV_COL_BLACK
    };
    for (int i = 0; i < 8; i++) {
        hal_disp_fill_rect(i * 40, 0, 40, 52, bars[i]);
    }

    const adv_display_cfg_t *cfg = hal_adv_display_cfg();
    char buf[72];
    hal_disp_draw_text(8, 60, "=== Cardputer ADV Mod Diagnostics & NVS ===", ADV_COL_YELLOW, ADV_COL_BLACK);
    snprintf(buf, sizeof(buf), "Display: Waveshare 2.4\" ILI9341 %dx%d rot=%d", ADV_LCD_W, ADV_LCD_H, cfg->rotation);
    hal_disp_draw_text(8, 76, buf, ADV_COL_WHITE, ADV_COL_BLACK);
    snprintf(buf, sizeof(buf), "SPI3: SCK=40 MOSI=14 CS=%d DC=%d RST=%d BL=%d",
             cfg->cs_pin, cfg->dc_pin, cfg->rst_pin, cfg->bl_pin);
    hal_disp_draw_text(8, 92, buf, ADV_COL_CYAN, ADV_COL_BLACK);
    snprintf(buf, sizeof(buf), "Free SRAM: %u B | Bat:%d%% | Brt:%d%% Vol:%d%%",
             (unsigned)hal_adv_free_sram(), hal_battery_percent(),
             hal_disp_get_brightness(), hal_audio_get_volume());
    hal_disp_draw_text(8, 108, buf, ADV_COL_GREEN, ADV_COL_BLACK);
    hal_wifi_status_str(buf, sizeof(buf));
    hal_disp_draw_text(8, 124, buf, ADV_COL_WHITE, ADV_COL_BLACK);
    hal_telnet_status_str(buf, sizeof(buf));
    hal_disp_draw_text(8, 136, buf, ADV_COL_CYAN, ADV_COL_BLACK);

    jev_choice_t c_dos[1], c_lnx[1], c_auto[1];
    uint64_t t0 = hal_time_us();
    jev_decide(JEV_DOMAIN_DOS, "show files", c_dos, 1);
    jev_decide(JEV_DOMAIN_LINUX, "free ram", c_lnx, 1);
    jev_decide(JEV_DOMAIN_AUTO, "open excel", c_auto, 1);
    uint64_t dt = hal_time_us() - t0;
    snprintf(buf, sizeof(buf), "Jev v2 (%u us): %s | %s | Auto:%s",
             (unsigned)dt, c_dos[0].cmd, c_lnx[0].cmd, c_auto[0].cmd);
    hal_disp_draw_text(8, 152, buf, ADV_COL_YELLOW, ADV_COL_BLACK);

    hal_disp_draw_text(8, 174, "Enter:Back | p:Pins | w:WiFi | t:TelnetKBD", ADV_COL_GRAY, ADV_COL_BLACK);

    printf("\n[DIAG] Free Internal SRAM: %u bytes | Bat: %d%% | Brt: %d%% | Vol: %d%% | IMU: %s\n",
           (unsigned)hal_adv_free_sram(), hal_battery_percent(),
           hal_disp_get_brightness(), hal_audio_get_volume(),
           hal_imu_available() ? "BMI270" : "none");
    printf("[DIAG] SPI3 Pins: CS=%d DC=%d RST=%d BL=%d rot=%d inv=%d\n",
           cfg->cs_pin, cfg->dc_pin, cfg->rst_pin, cfg->bl_pin, cfg->rotation, (int)cfg->invert);
    hal_telnet_status_str(buf, sizeof(buf));
    printf("[DIAG] %s\n", buf);
    printf("[DIAG] Jev Self-Test (%u us): DOS('show files')=%s (%d%%), LINUX('free ram')=%s (%d%%), AUTO('open excel')=%s (%d%%)\n",
           (unsigned)dt, c_dos[0].cmd, (int)(c_dos[0].prob * 100),
           c_lnx[0].cmd, (int)(c_lnx[0].prob * 100),
           c_auto[0].cmd, (int)(c_auto[0].prob * 100));
    printf("[DIAG] Press Enter to return, 'p' for NVS pins, 'w' for Wi-Fi NVS, or 't' for Telnet KBD: ");
    fflush(stdout);

    char cmd[64];
    hal_kbd_readline(cmd, sizeof(cmd), false);
    if (cmd[0] == 'p' || cmd[0] == 'P') {
        printf("[NVS-CFG] Enter 'cs dc rst bl rot inv' (e.g. '5 6 3 4 1 0'): ");
        fflush(stdout);
        hal_disp_draw_text(8, 194, "Type: cs dc rst bl rot inv + Enter", ADV_COL_CYAN, ADV_COL_BLACK);
        if (hal_kbd_readline(cmd, sizeof(cmd), false) > 0) {
            adv_display_cfg_t next = *cfg;
            int inv = next.invert ? 1 : 0;
            if (sscanf(cmd, "%d %d %d %d %d %d",
                       &next.cs_pin, &next.dc_pin, &next.rst_pin,
                       &next.bl_pin, &next.rotation, &inv) >= 4) {
                next.invert = (inv != 0);
                next.rotation &= 3;
                bool ok = hal_adv_save_display_cfg_nvs(&next);
                printf("[NVS-CFG] Saved to NVS: %s (CS=%d DC=%d RST=%d BL=%d rot=%d inv=%d)\n",
                       ok ? "OK" : "FAIL", next.cs_pin, next.dc_pin, next.rst_pin,
                       next.bl_pin, next.rotation, (int)next.invert);
                fflush(stdout);
            }
        }
    } else if (cmd[0] == 'w' || cmd[0] == 'W') {
        printf("[WIFI-CFG] Enter 'ssid pass': ");
        fflush(stdout);
        hal_disp_draw_text(8, 194, "Type: ssid pass + Enter", ADV_COL_CYAN, ADV_COL_BLACK);
        if (hal_kbd_readline(cmd, sizeof(cmd), false) > 0) {
            char ss[33] = "", pw[65] = "";
            if (sscanf(cmd, "%32s %64s", ss, pw) >= 1) {
                bool ok = hal_wifi_save_creds_nvs(ss, pw);
                printf("[WIFI-CFG] Saved to NVS: %s (SSID=%s)\n", ok ? "OK" : "FAIL", ss);
                fflush(stdout);
            }
        }
    } else if (cmd[0] == 't' || cmd[0] == 'T') {
        if (hal_telnet_active()) {
            hal_telnet_stop();
            printf("[TELNET] Remote Keyboard Bridge STOPPED\n");
        } else {
            bool ok = hal_telnet_start(23);
            hal_telnet_status_str(buf, sizeof(buf));
            printf("[TELNET] %s -> %s\n", ok ? "STARTED" : "FAILED (set Wi-Fi creds first)", buf);
        }
        fflush(stdout);
    }
}

#ifdef ESP_PLATFORM
void app_main(void)
#else
int multios_main_loop(void)
#endif
{
    hal_adv_init();
#ifdef ESP_PLATFORM
    ESP_LOGI(TAG, "Cardputer ADV Multi-OS booted (free internal SRAM: %u bytes)",
             (unsigned)hal_adv_free_sram());
#endif

    for (;;) {
        draw_launcher_menu();
        char choice[16];
        int n = hal_kbd_readline(choice, sizeof(choice), false);
        if (n <= 0) continue;

        if (choice[0] == '1') {
            uint32_t steps = (choice[1] == 't' || choice[1] == 'T') ? 50 : 0;
            char img_path[128] = "";
            if (steps == 0) {
                if (!sd_browse_files("DOS Disk Images (/sd/dos)", "/sd/dos", ".img",
                                     "Default / Built-in BIOS", img_path, sizeof(img_path))) {
                    continue;
                }
            }
            int64_t insns = rt_dos_run(img_path[0] ? img_path : NULL, steps);
            printf("\n[DOS] Finished: %lld 8086 insns | Free SRAM: %u bytes\n",
                   (long long)insns, (unsigned)hal_adv_free_sram());
            fflush(stdout);
        } else if (choice[0] == '2') {
            char elf_path[128] = "";
            if (!sd_browse_files("Linux ELF32 (/sd/linux)", "/sd/linux", ".elf",
                                 "Embedded mini_sh.elf (XIP)", elf_path, sizeof(elf_path))) {
                continue;
            }
            int rc = rt_linux_run(elf_path[0] ? elf_path : NULL);
            printf("[LINUX] Returned code=%d | Free SRAM: %u bytes\n",
                   rc, (unsigned)hal_adv_free_sram());
            fflush(stdout);
        } else if (choice[0] == '3') {
            int emb = (choice[1] == 'c' || choice[1] == 'C') ? 3 : 2;
            int rc = rt_win32_run(NULL, emb);
            printf("[WIN32:%s] Returned code=%d | Free SRAM: %u bytes\n",
                   (emb == 3) ? "CALC" : "GUI", rc, (unsigned)hal_adv_free_sram());
            fflush(stdout);
        } else if (choice[0] == '4') {
            if (choice[1] == 'a' || choice[1] == 'A') {
                int rc = rt_win32_run(NULL, 0);
                printf("[WIN32:ApiSet] Returned code=%d | Free SRAM: %u bytes\n",
                       rc, (unsigned)hal_adv_free_sram());
            } else if (choice[1] == 'b' || choice[1] == 'B') {
                int rc = rt_win32_run(NULL, 1);
                printf("[WIN32:Win7] Returned code=%d | Free SRAM: %u bytes\n",
                       rc, (unsigned)hal_adv_free_sram());
            } else {
                char exe_path[128] = "";
                if (!sd_browse_files("Win32 PE32 (/sd/win32)", "/sd/win32", ".exe",
                                     "Embedded test_apiset.exe", exe_path, sizeof(exe_path))) {
                    continue;
                }
                int rc = rt_win32_run(exe_path[0] ? exe_path : NULL, 0);
                printf("[WIN32] Returned code=%d | Free SRAM: %u bytes\n",
                       rc, (unsigned)hal_adv_free_sram());
            }
            fflush(stdout);
        } else if (choice[0] == '5') {
            run_jev_interactive();
        } else if (choice[0] == '6') {
            run_diagnostics_and_pin_cfg();
        } else if (choice[0] == '7') {
            uint32_t steps = (choice[1] == 't' || choice[1] == 'T') ? 20000 : 0;
            char rk_path[128] = "";
            if (steps == 0) {
                if (!sd_browse_files("UNIX V6 RK05 (/sd/unix)", "/sd/unix", ".rk",
                                     "Embedded PDP-11/40 Self-Test", rk_path, sizeof(rk_path))) {
                    continue;
                }
            }
            int64_t insns = rt_unix_run(rk_path[0] ? rk_path : NULL, steps);
            printf("\n[UNIX] Finished: %lld PDP-11 insns | Free SRAM: %u bytes\n",
                   (long long)insns, (unsigned)hal_adv_free_sram());
            fflush(stdout);
        } else if (choice[0] == '8') {
            uint32_t frames = (choice[1] == 't' || choice[1] == 'T') ? 5 : 0;
            char dsk_path[128] = "";
            if (frames == 0) {
                if (!sd_browse_files("Macintosh 128K (.dsk /sd/mac)", "/sd/mac", ".dsk",
                                     "Default / Embedded 68000 Test", dsk_path, sizeof(dsk_path))) {
                    continue;
                }
            }
            int f = rt_mac_run(dsk_path[0] ? dsk_path : NULL, frames);
            printf("[MAC] Finished: %d frames | Free SRAM: %u bytes\n",
                   f, (unsigned)hal_adv_free_sram());
            fflush(stdout);
        } else if (choice[0] == '9') {
            printf("[BOOT] Rebooting to M5Launcher...\n");
            fflush(stdout);
            hal_adv_deinit();
#ifdef ESP_PLATFORM
            vTaskDelay(pdMS_TO_TICKS(200));
            esp_restart();
#else
            return 0;
#endif
        }
    }
}
