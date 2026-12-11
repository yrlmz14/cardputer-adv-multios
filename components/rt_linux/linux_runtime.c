#include "linux_runtime.h"
#include "hal_adv.h"
#include "jev_engine.h"
#include "cpu_core.h"
#include "elf_loader.h"
#include "linux_hle.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
static const char *TAG = "rt_linux";
extern const uint8_t _binary_mini_sh_elf_start[];
extern const uint8_t _binary_mini_sh_elf_end[];
#endif

int rt_linux_run(const char *elf_path)
{
    memset(g_shared_arena, 0, sizeof(g_shared_arena));
    memset(g_shared_scratch, 0, sizeof(g_shared_scratch));

    hal_term_set_colors(ADV_COL_GREEN, ADV_COL_BLACK);
    hal_term_clear();
    hal_hud_status("Linux i386 HLE",
                   elf_path ? elf_path : "Embedded mini_sh.elf",
                   "Arena: 160 KB SRAM + XIP",
                   "Type 'exit' or Fn+Esc");

    guest_mem_map_t mem_map;
    cpu_state_t cpu;
    linux_hle_ctx_t hle_ctx;
    memset(&mem_map, 0, sizeof(mem_map));
    memset(&cpu, 0, sizeof(cpu));
    memset(&hle_ctx, 0, sizeof(hle_ctx));

    const char *argv[1] = { elf_path ? elf_path : "/bin/mini_sh" };
    int rc = -1;
    uint8_t *file_buf = NULL;

    if (elf_path && elf_path[0]) {
        FILE *fp = fopen(elf_path, "rb");
        if (fp) {
            fseek(fp, 0, SEEK_END);
            long sz = ftell(fp);
            fseek(fp, 0, SEEK_SET);
            if (sz > 0 && sz <= 96 * 1024) {
                file_buf = (uint8_t *)malloc((size_t)sz);
                if (file_buf && fread(file_buf, 1, (size_t)sz, fp) == (size_t)sz) {
                    rc = elf_load_mapped(file_buf, (size_t)sz,
                                         g_shared_arena, sizeof(g_shared_arena),
                                         &mem_map, &cpu, 1, argv);
                }
            }
            fclose(fp);
        }
    } else {
#ifdef ESP_PLATFORM
        size_t embedded_size = (size_t)(_binary_mini_sh_elf_end - _binary_mini_sh_elf_start);
        ESP_LOGI(TAG, "Booting embedded XIP mini_sh.elf (%u bytes, free SRAM: %u B)",
                 (unsigned)embedded_size, (unsigned)hal_adv_free_sram());
        rc = elf_load_mapped(_binary_mini_sh_elf_start, embedded_size,
                             g_shared_arena, sizeof(g_shared_arena),
                             &mem_map, &cpu, 1, argv);
#else
        FILE *fp = fopen("components/rt_linux/mini_sh.elf", "rb");
        if (fp) {
            fseek(fp, 0, SEEK_END);
            long sz = ftell(fp);
            fseek(fp, 0, SEEK_SET);
            file_buf = (uint8_t *)malloc((size_t)sz);
            if (file_buf && fread(file_buf, 1, (size_t)sz, fp) == (size_t)sz) {
                rc = elf_load_mapped(file_buf, (size_t)sz,
                                     g_shared_arena, sizeof(g_shared_arena),
                                     &mem_map, &cpu, 1, argv);
            }
            fclose(fp);
        }
#endif
    }

    if (rc != 0) {
        hal_term_write("Linux HLE: ELF load failed!\n", 28);
        free(file_buf);
        return rc;
    }

    linux_hle_init(&hle_ctx, &mem_map);
    cpu.hle_ctx = &hle_ctx;

    const cpu_exec_backend_t *backend = &cpu_interp_backend;
    backend->init(&cpu, g_shared_scratch, sizeof(g_shared_scratch));

    hal_kbd_clear_hotkeys();
    while (cpu.running) {
        if (hal_kbd_hotkey_menu_pending()) {
            hal_kbd_clear_hotkeys();
            hal_term_write("\n[Returning to Multi-OS Menu]\n", 30);
            break;
        }
        backend->run(&cpu, 25000);
#ifdef ESP_PLATFORM
        taskYIELD();
#endif
    }

    linux_hle_cleanup(&hle_ctx);
    free(file_buf);

    char msg[96];
    snprintf(msg, sizeof(msg), "\n[Linux HLE exited: code=%d, insns=%llu]\n",
             (int)cpu.exit_code, (unsigned long long)cpu.insn_count);
    hal_term_write(msg, strlen(msg));
    return (int)cpu.exit_code;
}
