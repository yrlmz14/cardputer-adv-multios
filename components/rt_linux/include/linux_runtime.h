#ifndef LINUX_RUNTIME_H
#define LINUX_RUNTIME_H

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Run the Linux i386 HLE runtime using the shared 160 KB static SRAM arena.
 * If `elf_path` is NULL, boots the embedded Flash XIP `mini_sh.elf`.
 * Otherwise loads the static EM_386 ELF binary from `/sd/linux/...`.
 * Returns the guest exit code (or negative on load error).
 */
int rt_linux_run(const char *elf_path);

#ifdef __cplusplus
}
#endif

#endif /* LINUX_RUNTIME_H */
