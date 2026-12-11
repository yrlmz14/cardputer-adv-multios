#ifndef SD_BROWSER_H
#define SD_BROWSER_H

#include <stdbool.h>
#include <stddef.h>

/**
 * Interactive file picker for `/sd/<subdir>` matching `ext` (e.g., ".img", ".elf", ".exe").
 * Always offers `default_label` as entry [0] (returns empty out_path = use built-in/default).
 * Returns true if user picked an entry, false if cancelled ('q').
 */
bool sd_browse_files(const char *title, const char *dir_path, const char *ext,
                     const char *default_label, char *out_path, size_t max_len);

#endif
