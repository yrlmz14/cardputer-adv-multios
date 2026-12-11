#ifndef JEV_ENGINE_H
#define JEV_ENGINE_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    JEV_DOMAIN_DOS = 0,
    JEV_DOMAIN_LINUX = 1,
    JEV_DOMAIN_OS_ROUTE = 2,
    JEV_DOMAIN_AUTO = 3,
} jev_domain_t;

typedef struct {
    int         index;
    const char *cmd;
    const char *desc;
    float       prob;       /* Calibrated softmax probability [0.0 .. 1.0] */
} jev_choice_t;

/**
 * Single-pass System One decision inference (0 heap allocations, ~2 KB stack).
 * Evaluates `query` against the typed command set for `domain` and writes the
 * top-k choices sorted by descending probability.
 *
 * Returns number of choices written (up to `top_k`), or 0 on empty query.
 */
int jev_decide(jev_domain_t domain, const char *query,
               jev_choice_t *out_choices, int top_k);

/** Total Flash .rodata weight size in bytes (0 static SRAM). */
size_t jev_model_flash_bytes(void);

/**
 * In-session Jev assistant rendered exclusively on the 240x135 built-in HUD
 * (does not disturb the 320x240 primary Waveshare display).
 * Writes chosen command into `out_cmd` and returns true if confirmed, false if cancelled.
 */
bool jev_run_hud_assistant(jev_domain_t domain, char *out_cmd, size_t max_len);

/** User-teachable custom macros (loaded from /sd/jev_custom.txt + in-memory) */
void jev_load_custom_rules(void);
bool jev_add_custom_rule(const char *intent, const char *cmd);

#ifdef __cplusplus
}
#endif

#endif /* JEV_ENGINE_H */
