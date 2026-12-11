#ifndef ELF_LOADER_H
#define ELF_LOADER_H

#include <stdint.h>
#include <stddef.h>
#include "cpu_core.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ELF32 Standard Definitions */
#define EI_NIDENT   16
#define ELFMAG0     0x7f
#define ELFMAG1     'E'
#define ELFMAG2     'L'
#define ELFMAG3     'F'
#define ELFCLASS32  1
#define ELFDATA2LSB 1
#define ET_EXEC     2
#define EM_386      3

#define PT_LOAD     1
#define PF_X        0x1
#define PF_W        0x2
#define PF_R        0x4

/* Linux i386 Auxiliary Vector types */
#define AT_NULL     0
#define AT_PHDR     3
#define AT_PHENT    4
#define AT_PHNUM    5
#define AT_PAGESZ   6
#define AT_ENTRY    9
#define AT_UID      11
#define AT_EUID     12
#define AT_GID      13
#define AT_EGID     14
#define AT_RANDOM   25

typedef struct {
    uint8_t  e_ident[EI_NIDENT];
    uint16_t e_type;
    uint16_t e_machine;
    uint32_t e_version;
    uint32_t e_entry;
    uint32_t e_phoff;
    uint32_t e_shoff;
    uint32_t e_flags;
    uint16_t e_ehsize;
    uint16_t e_phentsize;
    uint16_t e_phnum;
    uint16_t e_shentsize;
    uint16_t e_shnum;
    uint16_t e_shstrndx;
} __attribute__((packed)) Elf32_Ehdr;

typedef struct {
    uint32_t p_type;
    uint32_t p_offset;
    uint32_t p_vaddr;
    uint32_t p_paddr;
    uint32_t p_filesz;
    uint32_t p_memsz;
    uint32_t p_flags;
    uint32_t p_align;
} __attribute__((packed)) Elf32_Phdr;

/*
 * Load a static i386 ELF32 executable from a memory-mapped Flash pointer
 * (XIP via esp_partition_mmap) into the guest SRAM arena.
 *
 * - Executable/RO PT_LOAD segments remain in Flash XIP (never copied to SRAM).
 * - Writable PT_LOAD (.data) is copied into sram_arena, and .bss is zeroed.
 * - Sets up initial Linux i386 user stack (argc, argv, envp, auxv) at top of arena.
 *
 * Returns 0 on success, negative error code on failure.
 */
int elf_load_mapped(const uint8_t *elf_base, size_t elf_size,
                    uint8_t *sram_arena, size_t sram_size,
                    guest_mem_map_t *mem_out, cpu_state_t *cpu_out,
                    int argc, const char *const argv[]);

#ifdef ESP_PLATFORM
/*
 * Convenience wrapper: mmap the "guest_bin" Flash partition via esp_partition_mmap
 * and load the ELF directly via XIP.
 */
int elf_load_from_partition(const char *partition_label,
                            uint8_t *sram_arena, size_t sram_size,
                            guest_mem_map_t *mem_out, cpu_state_t *cpu_out,
                            int argc, const char *const argv[]);
#endif

#ifdef __cplusplus
}
#endif

#endif /* ELF_LOADER_H */
