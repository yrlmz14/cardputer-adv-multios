#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "avr11.h"
#include "kb11.h"
#include "unix_runtime.h"
#include "hal_adv.h"

#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
static const char *TAG = "rt_unix";
#endif

KB11 cpu;
volatile bool g_unix_exit_req = false;
static jmp_buf s_trapbuf;

[[noreturn]] void trap(uint16_t vec) {
    longjmp(s_trapbuf, vec ? (int)vec : -1);
}

/* Tiny real PDP-11/40 machine-code program (executed when no RK05 disk is mounted):
 * Prints "PDP-11/40 UNIX V6 READY (drop /sd/unix/unix_v6.rk)\r\n" via KL11 TX @ 0177566 and halts! */
static void load_pdp11_selftest_rom(uint16_t *core) {
    /*
     * 02000: MOV #02030, R0     ; 012700, 002030 (string addr)
     * 02004: MOVB (R0)+, R1     ; 112001
     * 02006: BEQ 02022          ; 001405
     * 02010: TSTB @#0177564     ; 105737, 177564
     * 02014: BPL 02010          ; 100375
     * 02016: MOVB R1, @#0177566 ; 110137, 177566
     * 02022: BR 02004           ; 000770 (wait: offset from 02024 to 02004 is -10 words = 0370)
     * 02024: HALT               ; 000000
     */
    const uint16_t prog[] = {
        0012700, 0002030, /* 02000: MOV #02030, R0 */
        0112001,          /* 02004: MOVB (R0)+, R1 */
        0001406,          /* 02006: BEQ 02024 (HALT) */
        0105737, 0177564, /* 02010: TSTB @#0177564 */
        0100375,          /* 02014: BPL 02010 */
        0110137, 0177566, /* 02016: MOVB R1, @#0177566 */
        0000770,          /* 02022: BR 02004 */
        0000000           /* 02024: HALT */
    };
    for (size_t i = 0; i < sizeof(prog) / sizeof(prog[0]); i++) {
        core[(02000 >> 1) + i] = prog[i];
    }
    const char *msg = "PDP-11/40 UNIX V6 OK (144K SRAM, drop /sd/unix/unix_v6.rk)\r\n";
    memcpy((uint8_t *)core + 02030, msg, strlen(msg) + 1);
}

extern "C" int64_t rt_unix_run(const char *rk05_path, uint32_t max_steps) {
    g_unix_exit_req = false;
    hal_kbd_clear_hotkeys();
    hal_term_clear();
    hal_term_set_colors(ADV_COL_GREEN, ADV_COL_BLACK);
    hal_hud_status("UNIX V6 (PDP-11)", "PDP-11/40 + KT11 MMU",
                   "144K SRAM | RK05 Disk", "Fn+Esc: Menu | Fn+J: Jev");

    memset(g_shared_arena, 0, ADV_SHARED_ARENA_SIZE);
    cpu.unibus.core = (uint16_t *)g_shared_arena;

    FILE *fp = nullptr;
    if (rk05_path && rk05_path[0]) {
        fp = fopen(rk05_path, "r+b");
        if (!fp) fp = fopen(rk05_path, "rb");
    }
    cpu.unibus.rk11.rk05 = fp;

    if (fp) {
        cpu.reset(02002, 0); /* Boot RK05 sector 0 via DEC KD bootrom */
        const char *hdr = "PDP-11/40 UNIX V6 Booting RK05 (type 'unix' at @ prompt)...\r\n";
        hal_term_write(hdr, strlen(hdr));
        hal_term_flush();
#ifdef ESP_PLATFORM
        ESP_LOGI(TAG, "Booting PDP-11/40 RK05 image: %s", rk05_path);
#endif
    } else {
        cpu.reset(02000, 0);
        load_pdp11_selftest_rom(cpu.unibus.core);
        cpu.R[7] = 02000;
#ifdef ESP_PLATFORM
        ESP_LOGI(TAG, "No RK05 disk: running embedded PDP-11/40 KL11 self-test ROM");
#endif
    }

    int64_t insns = 0;
    uint64_t last_clk_us = hal_time_us();
    uint32_t loop_cnt = 0;

    while (!g_unix_exit_req && !hal_kbd_hotkey_menu_pending()) {
        int vec = setjmp(s_trapbuf);
        if (vec != 0) {
            if (vec == -1) vec = 0;
            if (!fp && cpu.R[7] >= 02020 && cpu.R[7] <= 02030) {
                /* Embedded self-test ROM hit HALT cleanly! */
                break;
            }
            cpu.trapat((uint16_t)vec);
        }

        if ((cpu.itab[0].vec > 0) && (cpu.itab[0].pri > cpu.priority())) {
            cpu.trapat(cpu.itab[0].vec);
            cpu.popirq();
        } else if (!cpu.wtstate) {
            if (!fp && cpu.R[7] == 02024) break; /* Embedded self-test ROM HALT */
            cpu.step();
            insns++;
        }

        cpu.unibus.rk11.step();
        if ((++loop_cnt & 0x3Fu) == 0) {
            cpu.unibus.cons.poll();
            uint64_t now = hal_time_us();
            if (now - last_clk_us >= 16666ULL || (max_steps > 0 && (loop_cnt & 0x3FFFu) == 0)) {
                cpu.unibus.kw11.tick();
                last_clk_us = now;
            }
#ifdef ESP_PLATFORM
            if ((loop_cnt & 0x3FFu) == 0) taskYIELD();
#endif
        }

        if (max_steps > 0 && (insns >= (int64_t)max_steps || loop_cnt >= max_steps * 4u)) {
            break;
        }
    }

    if (fp) {
        fclose(fp);
        cpu.unibus.rk11.rk05 = nullptr;
    }
    hal_term_flush();
    return insns;
}
