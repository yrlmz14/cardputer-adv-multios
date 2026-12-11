#ifndef UNIX_RUNTIME_H
#define UNIX_RUNTIME_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Boot and run the PDP-11/40 + KT11 MMU + RK05 Bell Labs UNIX V6 emulator
 * inside the shared 144 KB static SRAM arena (zero extra static RAM).
 *
 * `rk05_path`: path to RK05 disk image (e.g., "/sd/unix/unix_v6.rk"),
 *              or NULL to run the built-in PDP-11/40 self-test program.
 * `max_steps`: if > 0, runs a bounded number of PDP-11 instructions (for QEMU self-test);
 *              if 0, runs interactively until Fn+Esc is pressed.
 *
 * Returns total PDP-11 instructions executed (or negative on error).
 */
int64_t rt_unix_run(const char *rk05_path, uint32_t max_steps);

#ifdef __cplusplus
}
#endif

#endif /* UNIX_RUNTIME_H */
