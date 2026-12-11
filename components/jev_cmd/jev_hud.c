#include "jev_engine.h"
#include "hal_adv.h"
#include <stdio.h>
#include <string.h>

bool jev_run_hud_assistant(jev_domain_t domain, char *out_cmd, size_t max_len)
{
    if (!out_cmd || max_len < 4) return false;
    out_cmd[0] = '\0';

    const char *dom_name = (domain == JEV_DOMAIN_DOS) ? "DOS" :
                           (domain == JEV_DOMAIN_LINUX) ? "Linux" : "OS";

    hal_hud_clear(ADV_COL_BLACK);
    hal_hud_fill_rect(0, 0, ADV_HUD_W, 18, ADV_COL_BLUE);
    char hdr[40];
    snprintf(hdr, sizeof(hdr), "Jev HUD [%s] (Enter=OK)", dom_name);
    hal_hud_draw_text(4, 5, hdr, ADV_COL_WHITE, ADV_COL_BLUE);
    hal_hud_draw_text(4, 24, "Intent:", ADV_COL_CYAN, ADV_COL_BLACK);

    printf("\n[JEV-HUD:%s] Intent: ", dom_name);
    fflush(stdout);

    char query[64];
    int qlen = hal_kbd_readline(query, sizeof(query), false);
    if (qlen <= 0) {
        hal_hud_draw_text(4, 42, "(cancelled)", ADV_COL_GRAY, ADV_COL_BLACK);
        return false;
    }

    jev_choice_t top[3];
    uint64_t t0 = hal_time_us();
    int n = jev_decide(domain, query, top, 3);
    uint64_t dt = hal_time_us() - t0;
    if (n <= 0) return false;

    hal_hud_clear(ADV_COL_NAVY);
    snprintf(hdr, sizeof(hdr), "Jev [%s] %u us", dom_name, (unsigned)dt);
    hal_hud_draw_text(4, 4, hdr, ADV_COL_YELLOW, ADV_COL_NAVY);

    printf("[JEV-HUD:%s] (%u us) ", dom_name, (unsigned)dt);
    for (int i = 0; i < n; i++) {
        int pct = (int)(top[i].prob * 100.0f + 0.5f);
        char line[40];
        snprintf(line, sizeof(line), "%d) %-8s %3d%%", i + 1, top[i].cmd, pct);
        hal_hud_draw_text(4, 22 + i * 28, line, (i == 0) ? ADV_COL_GREEN : ADV_COL_WHITE, ADV_COL_NAVY);
        int bw = (int)(top[i].prob * 224.0f);
        if (bw < 2) bw = 2;
        hal_hud_fill_rect(4, 34 + i * 28, 224, 5, ADV_COL_DKGRAY);
        hal_hud_fill_rect(4, 34 + i * 28, bw, 5, (i == 0) ? ADV_COL_GREEN : ADV_COL_CYAN);
        printf("%d:%s(%d%%) ", i + 1, top[i].cmd, pct);
    }
    printf("-> Pick [Enter=#1, 1-3, q=cancel]: ");
    fflush(stdout);

    hal_hud_draw_text(4, 118, "Enter=#1 | 1/2/3 | q=Cancel", ADV_COL_CYAN, ADV_COL_NAVY);

    char pick[8];
    int plen = hal_kbd_readline(pick, sizeof(pick), false);
    int idx = 0;
    if (plen > 0) {
        if (pick[0] == 'q' || pick[0] == 'Q') return false;
        if (pick[0] >= '1' && pick[0] <= '3') {
            int p = pick[0] - '1';
            if (p < n) idx = p;
        }
    }

    strncpy(out_cmd, top[idx].cmd, max_len - 1);
    out_cmd[max_len - 1] = '\0';
    printf("[JEV-HUD] Injecting: %s\n", out_cmd);
    fflush(stdout);
    return true;
}
