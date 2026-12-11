#include "win32_runtime.h"
#include "hal_adv.h"
#include "types.h"
#include "memory.h"
#include "teb_peb.h"
#include "apiset.h"
#include "hle.h"
#include "sync.h"
#include "pe_loader.h"
#include "cpu.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern void register_kernel32_base_apis(void);
extern void register_win7_10_syscalls(void);
extern void register_ucrt_apis(void);
extern void register_msvcrt_apis(void);
extern void register_user32_apis(void);
extern void register_gdi_adv_apis(void);
extern void msvcrt_init_cmdline(int argc, char **argv);
extern void kernel32_set_command_line(int argc, char **argv);

#ifdef ESP_PLATFORM
#include "esp_log.h"
static const char *TAG = "rt_win32";
extern const uint8_t _binary_test_apiset_exe_start[];
extern const uint8_t _binary_test_apiset_exe_end[];
extern const uint8_t _binary_test_win7_exe_start[];
extern const uint8_t _binary_test_win7_exe_end[];
extern const uint8_t _binary_win32_gui_demo_exe_start[];
extern const uint8_t _binary_win32_gui_demo_exe_end[];
extern const uint8_t _binary_win32_calc_exe_start[];
extern const uint8_t _binary_win32_calc_exe_end[];
#endif

int rt_win32_run(const char *exe_path, int embedded_id)
{
    bool is_gui = (embedded_id == 2 || embedded_id == 3);
    hal_term_set_colors(ADV_COL_CYAN, ADV_COL_BLACK);
    if (!is_gui) hal_term_clear();

    const char *label = exe_path ? exe_path :
                        (embedded_id == 3 ? "win32_calc.exe (Flash)" :
                         embedded_id == 2 ? "win32_gui_demo.exe (Flash)" :
                         embedded_id == 1 ? "test_win7.exe (Flash)" : "test_apiset.exe (Flash)");
    hal_hud_status("Win32 HLE (PE32)",
                   label,
                   "160 KB Segmented Arena",
                   is_gui ? "GDI/User32 320x240 GUI" : "Windows 10 ApiSet HLE");

    if (!is_gui) {
        char hdr[96];
        snprintf(hdr, sizeof(hdr), "Win32 HLE (ESP32-S3 0-PSRAM) | %s\n", label);
        hal_term_write(hdr, strlen(hdr));
    }

    if (win32_mem_init(ADV_SHARED_ARENA_SIZE) != 0) {
        hal_term_write("Win32 HLE: win32_mem_init failed!\n", 34);
        return -1;
    }

    hle_init(false);
    register_kernel32_base_apis();
    register_win7_10_syscalls();
    register_ucrt_apis();
    register_msvcrt_apis();
    register_gdi_adv_apis();
    register_user32_apis();

    char *argv_buf[1] = { (char *)label };
    msvcrt_init_cmdline(1, argv_buf);
    kernel32_set_command_line(1, argv_buf);

    /* Allocate compact 16 KB stack inside shared 160 KB arena */
    DWORD stack_size = 16 * 1024;
    DWORD stack_base = mem_virtual_alloc(0x000F0000u, stack_size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (stack_base == 0) {
        hal_term_write("Win32 HLE: stack alloc failed!\n", 31);
        mem_cleanup();
        return -2;
    }
    DWORD stack_top = stack_base + stack_size - 32;

    LoadedPE pe;
    memset(&pe, 0, sizeof(pe));
    int rc = -1;

    if (exe_path && exe_path[0]) {
        rc = pe_load(exe_path, &pe);
    } else {
#ifdef ESP_PLATFORM
        const uint8_t *start = (embedded_id == 3) ? _binary_win32_calc_exe_start :
                               (embedded_id == 2) ? _binary_win32_gui_demo_exe_start :
                               (embedded_id == 1) ? _binary_test_win7_exe_start : _binary_test_apiset_exe_start;
        const uint8_t *end   = (embedded_id == 3) ? _binary_win32_calc_exe_end :
                               (embedded_id == 2) ? _binary_win32_gui_demo_exe_end :
                               (embedded_id == 1) ? _binary_test_win7_exe_end   : _binary_test_apiset_exe_end;
        ESP_LOGI(TAG, "Loading embedded PE32 (%u bytes, free SRAM: %u B)",
                 (unsigned)(end - start), (unsigned)hal_adv_free_sram());
        rc = pe_load_buffer(start, (size_t)(end - start), &pe);
#else
        const char *path = (embedded_id == 3) ? "components/rt_win32/win32_calc.exe" :
                           (embedded_id == 2) ? "components/rt_win32/win32_gui_demo.exe" :
                           (embedded_id == 1) ? "components/rt_win32/test_win7.exe"
                                              : "components/rt_win32/test_apiset.exe";
        rc = pe_load(path, &pe);
#endif
    }

    if (rc != 0) {
        hal_term_write("Win32 HLE: PE32 load failed!\n", 29);
        mem_cleanup();
        return -3;
    }

    init_teb_peb_shared_data(WIN_VER_10, pe.image_base);

    CPUState cpu;
    cpu_init(&cpu, pe.entry_point, stack_top, DEFAULT_TEB_ADDRESS);

    /* Push sentinel return address so returning from entry point cleanly halts */
    cpu.esp -= 4;
    mem_write_u32(cpu.esp, 0xDEADBEEFu);

    cpu_run(&cpu, 0);

    int exit_code = (int)cpu.exit_code;
    char done[112];
    snprintf(done, sizeof(done),
             "\n[Win32 HLE finished: exit=%d | insns=%llu | arena=%u/%u KB]\n",
             exit_code,
             (unsigned long long)cpu.instruction_count,
             (unsigned)(g_mem.current_committed / 1024),
             (unsigned)(g_mem.max_commit_limit / 1024));
    if (is_gui) {
        printf("%s", done);
        fflush(stdout);
    } else {
        hal_term_write(done, strlen(done));
    }

    mem_cleanup();
    return exit_code;
}
