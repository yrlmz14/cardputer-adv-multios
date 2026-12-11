#ifndef CPU_CORE_H
#define CPU_CORE_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Strict SRAM budget constants */
#define GUEST_SRAM_SIZE     (160 * 1024)  /* 160 KB contiguous SRAM arena (.data/.bss/brk/mmap/stack) */
#define JIT_CACHE_SIZE      (32 * 1024)   /* 32 KB JIT code cache / dispatch buffer */

/* x86 EFLAGS bitmasks */
#define EFLAGS_CF           (1U << 0)
#define EFLAGS_PF           (1U << 2)
#define EFLAGS_AF           (1U << 4)
#define EFLAGS_ZF           (1U << 6)
#define EFLAGS_SF           (1U << 7)
#define EFLAGS_DF           (1U << 10)
#define EFLAGS_OF           (1U << 11)

/* Standard x86 32-bit register indices */
enum {
    REG_EAX = 0,
    REG_ECX = 1,
    REG_EDX = 2,
    REG_EBX = 3,
    REG_ESP = 4,
    REG_EBP = 5,
    REG_ESI = 6,
    REG_EDI = 7
};

/*
 * Two-region zero-allocation guest memory map:
 *   1. Flash XIP (.text + .rodata): Read/Exec directly via esp_partition_mmap
 *   2. SRAM Arena (.data + .bss + brk + mmap2 + stack): Read/Write in internal SRAM
 */
typedef struct {
    /* Flash XIP / RO region */
    uint32_t       ro_vaddr_start;
    uint32_t       ro_vaddr_end;
    const uint8_t *ro_host_ptr;

    /* SRAM RW arena */
    uint32_t       rw_vaddr_start;
    uint32_t       rw_vaddr_end;    /* rw_vaddr_start + GUEST_SRAM_SIZE */
    uint8_t       *rw_host_ptr;

    /* Dynamic heap/mmap watermarks inside SRAM arena */
    uint32_t       brk_start;
    uint32_t       brk_cur;
    uint32_t       mmap_top;        /* Grows downward from below stack guard, or upward */
    uint32_t       stack_bottom;    /* Lowest allowed stack VA */
} guest_mem_map_t;

typedef struct cpu_state {
    union {
        uint32_t regs[8];
        struct {
            uint32_t eax, ecx, edx, ebx, esp, ebp, esi, edi;
        };
    };
    uint32_t eip;
    uint32_t eflags;
    uint32_t gs_base;       /* TLS base set by set_thread_area (243) */

    guest_mem_map_t *mem;
    void *hle_ctx;          /* Opaque pointer to linux_hle_ctx_t */

    bool     running;
    int32_t  exit_code;
    uint64_t insn_count;
} cpu_state_t;

/*
 * Pluggable CPU execution backend interface.
 * Implement this struct to drop in an x86-to-Xtensa JIT without changing
 * the ELF loader or Linux HLE syscall layer.
 */
typedef struct cpu_exec_backend {
    const char *name;
    int  (*init)(cpu_state_t *cpu, void *code_cache, size_t cache_size);
    int  (*run)(cpu_state_t *cpu, uint32_t max_cycles);
    void (*invalidate_cache)(uint32_t vaddr, uint32_t len);
} cpu_exec_backend_t;

/* Built-in lightweight i386 interpreter backend */
extern const cpu_exec_backend_t cpu_interp_backend;

/* O(1) zero-allocation guest virtual -> host pointer translation */
static inline void *guest_vaddr_to_host(const guest_mem_map_t *mem,
                                        uint32_t vaddr, uint32_t len, bool write)
{
    if (vaddr >= mem->rw_vaddr_start && (vaddr + len) <= mem->rw_vaddr_end && (vaddr + len) >= vaddr) {
        return (void *)(mem->rw_host_ptr + (vaddr - mem->rw_vaddr_start));
    }
    if (!write && mem->ro_host_ptr != NULL &&
        vaddr >= mem->ro_vaddr_start && (vaddr + len) <= mem->ro_vaddr_end && (vaddr + len) >= vaddr) {
        return (void *)(mem->ro_host_ptr + (vaddr - mem->ro_vaddr_start));
    }
    return NULL;
}

/* Unaligned little-endian memory helpers (ESP32-S3 handles unaligned 32-bit, but memcpy/byte-ops are portable) */
static inline uint8_t guest_read8(const guest_mem_map_t *mem, uint32_t vaddr, bool *ok)
{
    const uint8_t *p = (const uint8_t *)guest_vaddr_to_host(mem, vaddr, 1, false);
    if (!p) { *ok = false; return 0; }
    return *p;
}

static inline uint16_t guest_read16(const guest_mem_map_t *mem, uint32_t vaddr, bool *ok)
{
    const uint8_t *p = (const uint8_t *)guest_vaddr_to_host(mem, vaddr, 2, false);
    if (!p) { *ok = false; return 0; }
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static inline uint32_t guest_read32(const guest_mem_map_t *mem, uint32_t vaddr, bool *ok)
{
    const uint8_t *p = (const uint8_t *)guest_vaddr_to_host(mem, vaddr, 4, false);
    if (!p) { *ok = false; return 0; }
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline void guest_write8(const guest_mem_map_t *mem, uint32_t vaddr, uint8_t val, bool *ok)
{
    uint8_t *p = (uint8_t *)guest_vaddr_to_host(mem, vaddr, 1, true);
    if (!p) { *ok = false; return; }
    *p = val;
}

static inline void guest_write16(const guest_mem_map_t *mem, uint32_t vaddr, uint16_t val, bool *ok)
{
    uint8_t *p = (uint8_t *)guest_vaddr_to_host(mem, vaddr, 2, true);
    if (!p) { *ok = false; return; }
    p[0] = (uint8_t)(val & 0xFF);
    p[1] = (uint8_t)(val >> 8);
}

static inline void guest_write32(const guest_mem_map_t *mem, uint32_t vaddr, uint32_t val, bool *ok)
{
    uint8_t *p = (uint8_t *)guest_vaddr_to_host(mem, vaddr, 4, true);
    if (!p) { *ok = false; return; }
    p[0] = (uint8_t)(val & 0xFF);
    p[1] = (uint8_t)((val >> 8) & 0xFF);
    p[2] = (uint8_t)((val >> 16) & 0xFF);
    p[3] = (uint8_t)((val >> 24) & 0xFF);
}

#ifdef __cplusplus
}
#endif

#endif /* CPU_CORE_H */
