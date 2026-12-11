#ifndef MAC_RUNTIME_H
#define MAC_RUNTIME_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Boot and run the Macintosh 128K (Motorola 68000 via umac + Musashi)
 * inside the shared 144 KB static SRAM arena (128 KB Mac RAM, 0 extra static SRAM).
 *
 * `dsk_path`: path to Mac 400K/800K floppy image (e.g. "/sd/mac/system1.dsk"), or NULL.
 *             Automatically loads "/sd/mac/vMac.ROM" (128 KB Mac Plus v3 ROM) cached
 *             XIP in Flash when present, or runs the embedded open-source 68000
 *             Macintosh self-test ROM when no SD ROM is present.
 * `max_frames`: if > 0, runs a bounded number of frames (for automated QEMU self-test);
 *               if 0, runs interactively until Fn+Esc is pressed.
 *
 * Returns number of 68000 frames executed (or negative on error).
 */
int rt_mac_run(const char *dsk_path, uint32_t max_frames);

#ifdef __cplusplus
}
#endif

#endif /* MAC_RUNTIME_H */
