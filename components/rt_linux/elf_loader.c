#include "elf_loader.h"
#include <string.h>
#include <stdio.h>

#ifdef ESP_PLATFORM
#include "esp_partition.h"
#include "esp_log.h"
static const char *TAG = "elf_loader";
#endif

static uint32_t stack_push_bytes(guest_mem_map_t *mem, uint32_t *sp, const void *data, uint32_t len)
{
    *sp -= len;
    void *dst = guest_vaddr_to_host(mem, *sp, len, true);
    if (!dst) return 0;
    memcpy(dst, data, len);
    return *sp;
}

static uint32_t stack_push_u32(guest_mem_map_t *mem, uint32_t *sp, uint32_t val)
{
    *sp -= 4;
    bool ok = true;
    guest_write32(mem, *sp, val, &ok);
    return ok ? *sp : 0;
}

int elf_load_mapped(const uint8_t *elf_base, size_t elf_size,
                    uint8_t *sram_arena, size_t sram_size,
                    guest_mem_map_t *mem_out, cpu_state_t *cpu_out,
                    int argc, const char *const argv[])
{
    if (!elf_base || !sram_arena || !mem_out || !cpu_out || elf_size < sizeof(Elf32_Ehdr)) {
        return -1;
    }

    const Elf32_Ehdr *ehdr = (const Elf32_Ehdr *)elf_base;

    /* Validate ELF32 i386 static executable */
    if (ehdr->e_ident[0] != ELFMAG0 || ehdr->e_ident[1] != ELFMAG1 ||
        ehdr->e_ident[2] != ELFMAG2 || ehdr->e_ident[3] != ELFMAG3 ||
        ehdr->e_ident[4] != ELFCLASS32 || ehdr->e_ident[5] != ELFDATA2LSB ||
        ehdr->e_type != ET_EXEC || ehdr->e_machine != EM_386) {
        return -2;
    }

    if (ehdr->e_phoff + (uint32_t)ehdr->e_phnum * sizeof(Elf32_Phdr) > elf_size) {
        return -3;
    }

    const Elf32_Phdr *phdrs = (const Elf32_Phdr *)(elf_base + ehdr->e_phoff);

    memset(mem_out, 0, sizeof(*mem_out));
    memset(cpu_out, 0, sizeof(*cpu_out));
    memset(sram_arena, 0, sram_size);

    uint32_t ro_min = 0xFFFFFFFFu;
    uint32_t ro_max = 0;
    uint32_t ro_base_delta = 0;
    bool     has_ro = false;

    uint32_t rw_min = 0xFFFFFFFFu;
    uint32_t rw_max = 0;
    bool     has_rw = false;

    /* Pass 1: Determine virtual address bounds for RO (Flash XIP) and RW (SRAM) */
    for (uint16_t i = 0; i < ehdr->e_phnum; i++) {
        const Elf32_Phdr *ph = &phdrs[i];
        if (ph->p_type != PT_LOAD || ph->p_memsz == 0) continue;
        if (ph->p_offset + ph->p_filesz > elf_size) return -4;

        if (ph->p_flags & PF_W) {
            if (!has_rw) {
                rw_min = ph->p_vaddr;
                rw_max = ph->p_vaddr + ph->p_memsz;
                has_rw = true;
            } else {
                if (ph->p_vaddr < rw_min) rw_min = ph->p_vaddr;
                if (ph->p_vaddr + ph->p_memsz > rw_max) rw_max = ph->p_vaddr + ph->p_memsz;
            }
        } else {
            uint32_t delta = ph->p_vaddr - ph->p_offset;
            if (!has_ro) {
                ro_min = ph->p_vaddr;
                ro_max = ph->p_vaddr + ph->p_filesz;
                ro_base_delta = delta;
                has_ro = true;
            } else {
                if (delta != ro_base_delta) {
                    /* Discontiguous RO segment offset; clamp or reject */
                    return -5;
                }
                if (ph->p_vaddr < ro_min) ro_min = ph->p_vaddr;
                if (ph->p_vaddr + ph->p_filesz > ro_max) ro_max = ph->p_vaddr + ph->p_filesz;
            }
        }
    }

    if (!has_ro) return -6;

    /* Map Flash XIP RO region directly without copying to SRAM */
    mem_out->ro_vaddr_start = ro_base_delta;
    mem_out->ro_vaddr_end   = ro_max;
    mem_out->ro_host_ptr    = elf_base;

    /* Configure SRAM RW arena */
    if (has_rw) {
        uint32_t rw_aligned_start = rw_min & ~0xFFFu;
        uint32_t rw_needed = rw_max - rw_aligned_start;
        if (rw_needed + 4096u > sram_size) {
            return -7; /* Does not fit in SRAM arena */
        }
        mem_out->rw_vaddr_start = rw_aligned_start;
        mem_out->rw_vaddr_end   = rw_aligned_start + (uint32_t)sram_size;
        mem_out->rw_host_ptr    = sram_arena;

        /* Pass 2: Copy .data into SRAM arena (.bss is already zeroed) */
        for (uint16_t i = 0; i < ehdr->e_phnum; i++) {
            const Elf32_Phdr *ph = &phdrs[i];
            if (ph->p_type != PT_LOAD || !(ph->p_flags & PF_W)) continue;
            if (ph->p_filesz > 0) {
                uint32_t off = ph->p_vaddr - mem_out->rw_vaddr_start;
                memcpy(sram_arena + off, elf_base + ph->p_offset, ph->p_filesz);
            }
        }
        mem_out->brk_start = (rw_max + 15u) & ~15u;
    } else {
        uint32_t rw_aligned_start = (ro_max + 0xFFFu) & ~0xFFFu;
        mem_out->rw_vaddr_start = rw_aligned_start;
        mem_out->rw_vaddr_end   = rw_aligned_start + (uint32_t)sram_size;
        mem_out->rw_host_ptr    = sram_arena;
        mem_out->brk_start      = rw_aligned_start;
    }

    mem_out->brk_cur      = mem_out->brk_start;
    mem_out->stack_bottom = mem_out->rw_vaddr_end - (16u * 1024u); /* Reserve top 16KB for stack */
    mem_out->mmap_top     = mem_out->stack_bottom;

    /*
     * Build Linux i386 initial user stack at top of SRAM arena:
     *   [strings: argv[], envp[], AT_RANDOM 16 bytes]
     *   [auxv: {type, val} ..., {AT_NULL, 0}]
     *   [envp: NULL]
     *   [argv: ptr0, ptr1, ..., NULL]
     *   [argc]  <-- ESP
     */
    uint32_t sp = mem_out->rw_vaddr_end;

    /* 16 random bytes for AT_RANDOM */
    static const uint8_t rand_seed[16] = {
        0x13, 0x37, 0xCA, 0xFE, 0xDE, 0xAD, 0xBE, 0xEF,
        0x42, 0x99, 0xA5, 0x5A, 0x01, 0x23, 0x45, 0x67
    };
    uint32_t at_random_va = stack_push_bytes(mem_out, &sp, rand_seed, 16);

    /* Push argv strings */
    uint32_t argv_vas[16];
    int safe_argc = (argc > 16) ? 16 : argc;
    for (int i = safe_argc - 1; i >= 0; i--) {
        uint32_t slen = (uint32_t)strlen(argv[i]) + 1u;
        argv_vas[i] = stack_push_bytes(mem_out, &sp, argv[i], slen);
    }

    /* Align SP to 16 bytes */
    sp &= ~15u;

    /* Push auxv pairs (in reverse order) */
    stack_push_u32(mem_out, &sp, 0);
    stack_push_u32(mem_out, &sp, AT_NULL);

    stack_push_u32(mem_out, &sp, at_random_va);
    stack_push_u32(mem_out, &sp, AT_RANDOM);

    stack_push_u32(mem_out, &sp, ehdr->e_entry);
    stack_push_u32(mem_out, &sp, AT_ENTRY);

    stack_push_u32(mem_out, &sp, ehdr->e_phnum);
    stack_push_u32(mem_out, &sp, AT_PHNUM);

    stack_push_u32(mem_out, &sp, ehdr->e_phentsize);
    stack_push_u32(mem_out, &sp, AT_PHENT);

    stack_push_u32(mem_out, &sp, mem_out->ro_vaddr_start + ehdr->e_phoff);
    stack_push_u32(mem_out, &sp, AT_PHDR);

    stack_push_u32(mem_out, &sp, 4096);
    stack_push_u32(mem_out, &sp, AT_PAGESZ);

    /* envp[0] = NULL */
    stack_push_u32(mem_out, &sp, 0);

    /* argv[safe_argc] = NULL, then argv[0..safe_argc-1] */
    stack_push_u32(mem_out, &sp, 0);
    for (int i = safe_argc - 1; i >= 0; i--) {
        stack_push_u32(mem_out, &sp, argv_vas[i]);
    }

    /* argc */
    stack_push_u32(mem_out, &sp, (uint32_t)safe_argc);

    cpu_out->mem     = mem_out;
    cpu_out->eip     = ehdr->e_entry;
    cpu_out->esp     = sp;
    cpu_out->eflags  = 0x202; /* IF=1, reserved bit 1=1 */
    cpu_out->running = true;

#ifdef ESP_PLATFORM
    ESP_LOGI(TAG, "ELF loaded: entry=0x%08lx RO=[0x%08lx..0x%08lx] (XIP) RW=[0x%08lx..0x%08lx] brk=0x%08lx esp=0x%08lx",
             (unsigned long)cpu_out->eip,
             (unsigned long)mem_out->ro_vaddr_start, (unsigned long)mem_out->ro_vaddr_end,
             (unsigned long)mem_out->rw_vaddr_start, (unsigned long)mem_out->rw_vaddr_end,
             (unsigned long)mem_out->brk_start, (unsigned long)cpu_out->esp);
#endif

    return 0;
}

#ifdef ESP_PLATFORM
int elf_load_from_partition(const char *partition_label,
                            uint8_t *sram_arena, size_t sram_size,
                            guest_mem_map_t *mem_out, cpu_state_t *cpu_out,
                            int argc, const char *const argv[])
{
    const esp_partition_t *part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, 0x40, partition_label);
    if (!part) {
        ESP_LOGE(TAG, "Partition '%s' not found", partition_label);
        return -10;
    }

    const void *mapped_ptr = NULL;
    static esp_partition_mmap_handle_t mmap_handle;
    esp_err_t err = esp_partition_mmap(part, 0, part->size,
                                       ESP_PARTITION_MMAP_DATA,
                                       &mapped_ptr, &mmap_handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_partition_mmap failed: %s", esp_err_to_name(err));
        return -11;
    }

    return elf_load_mapped((const uint8_t *)mapped_ptr, part->size,
                           sram_arena, sram_size, mem_out, cpu_out, argc, argv);
}
#endif
