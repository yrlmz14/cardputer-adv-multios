#ifndef DOS_RUNTIME_H
#define DOS_RUNTIME_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Boot and run the ADV86 8086 DOS / Windows 1.01 & 2.03 emulator using
 * the shared 160 KB static SRAM arena (128 KB LRU page cache + Flash swap = 512 KB RAM).
 *
 * `img_path`: path to floppy/HDD image (e.g., "/sd/dos/win1.img"), or NULL for built-in BIOS/ROM.
 * `max_steps`: if > 0, runs a bounded number of 8086 instruction batches (used for automated QEMU self-test);
 *              if 0, runs interactively until Fn+Esc is pressed.
 *
 * Returns total 8086 instructions executed (or negative on init error).
 */
int64_t rt_dos_run(const char *img_path, uint32_t max_steps);

#ifdef __cplusplus
}
#endif

#endif /* DOS_RUNTIME_H */
