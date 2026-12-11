#include "sd_browser.h"
#include "hal_adv.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define MAX_BROWSE_ITEMS 14

static bool has_ext(const char *name, const char *ext)
{
    if (!ext || !ext[0]) return true;
    size_t nlen = strlen(name), elen = strlen(ext);
    if (nlen < elen) return false;
    return strcasecmp(name + nlen - elen, ext) == 0;
}

bool sd_browse_files(const char *title, const char *dir_path, const char *ext,
                     const char *default_label, char *out_path, size_t max_len)
{
    if (!out_path || max_len < 4) return false;
    out_path[0] = '\0';

    char names[MAX_BROWSE_ITEMS][64];
    int count = 0;

    DIR *d = opendir(dir_path);
    if (d) {
        struct dirent *ent;
        while ((ent = readdir(d)) != NULL && count < MAX_BROWSE_ITEMS) {
            if (ent->d_name[0] == '.') continue;
            if (!has_ext(ent->d_name, ext)) continue;
            strncpy(names[count], ent->d_name, sizeof(names[count]) - 1);
            names[count][sizeof(names[count]) - 1] = '\0';
            count++;
        }
        closedir(d);
    }

    /* If no SD files found, launch built-in default directly */
    if (count == 0) {
        return true;
    }

    hal_disp_clear(ADV_COL_BLACK);
    hal_disp_fill_rect(0, 0, ADV_LCD_W, 22, ADV_COL_BLUE);
    hal_disp_draw_text(8, 7, title ? title : "SD File Picker", ADV_COL_WHITE, ADV_COL_BLUE);

    char row[72];
    snprintf(row, sizeof(row), "[0] %s", default_label ? default_label : "Built-in Default");
    hal_disp_draw_text(8, 30, row, ADV_COL_YELLOW, ADV_COL_BLACK);
    printf("\n[SD] %s (%s):\n  [0] %s\n", title, dir_path, default_label);

    for (int i = 0; i < count; i++) {
        snprintf(row, sizeof(row), "[%d] %.44s", i + 1, names[i]);
        hal_disp_draw_text(8, 44 + i * 12, row, ADV_COL_GREEN, ADV_COL_BLACK);
        printf("  [%d] %s\n", i + 1, names[i]);
    }
    hal_disp_draw_text(8, 224, "Enter index (0..N) or q to cancel", ADV_COL_GRAY, ADV_COL_BLACK);
    printf("Pick [0..%d, q=cancel]: ", count);
    fflush(stdout);

    char line[16];
    int n = hal_kbd_readline(line, sizeof(line), false);
    if (n <= 0 || line[0] == 'q' || line[0] == 'Q') return false;
    int idx = atoi(line);
    if (idx <= 0 || idx > count) {
        out_path[0] = '\0';
        return true;
    }
    snprintf(out_path, max_len, "%s/%s", dir_path, names[idx - 1]);
    return true;
}
