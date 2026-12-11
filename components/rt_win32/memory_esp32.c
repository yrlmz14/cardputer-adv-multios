#include "memory.h"
#include "hal_adv.h"
#include <string.h>
#include <stdio.h>

MemoryManager g_mem = {0};

static DWORD align_up(DWORD val, DWORD align)
{
    return (val + align - 1u) & ~(align - 1u);
}

int win32_mem_init(size_t max_commit_bytes)
{
    memset(&g_mem, 0, sizeof(g_mem));
    g_mem.arena = g_shared_arena;
    g_mem.arena_size = ADV_SHARED_ARENA_SIZE;
    g_mem.arena_used = 0;
    g_mem.current_committed = 0;
    g_mem.max_commit_limit = (max_commit_bytes > 0 && max_commit_bytes <= ADV_SHARED_ARENA_SIZE)
                             ? max_commit_bytes : ADV_SHARED_ARENA_SIZE;
    g_mem.next_free_search = 0x00200000u;
    memset(g_mem.arena, 0, g_mem.arena_size);
    return 0;
}

void mem_cleanup(void)
{
    memset(&g_mem, 0, sizeof(g_mem));
}

void *mem_to_host(DWORD vaddr)
{
    if (vaddr == 0) return NULL;
    for (int i = 0; i < WIN32_MAX_SEGMENTS; i++) {
        Win32Segment *s = &g_mem.segs[i];
        if (s->in_use && vaddr >= s->vaddr && vaddr < (s->vaddr + s->size)) {
            return (void *)(s->host_ptr + (vaddr - s->vaddr));
        }
    }
    return NULL;
}

DWORD host_to_mem(const void *ptr)
{
    if (!ptr) return 0;
    const uint8_t *p = (const uint8_t *)ptr;
    for (int i = 0; i < WIN32_MAX_SEGMENTS; i++) {
        Win32Segment *s = &g_mem.segs[i];
        if (s->in_use && p >= s->host_ptr && p < (s->host_ptr + s->size)) {
            return s->vaddr + (DWORD)(p - s->host_ptr);
        }
    }
    return 0;
}

static bool range_overlaps(DWORD base, DWORD size)
{
    DWORD end = base + size;
    for (int i = 0; i < WIN32_MAX_SEGMENTS; i++) {
        Win32Segment *s = &g_mem.segs[i];
        if (!s->in_use) continue;
        DWORD send = s->vaddr + s->size;
        if (base < send && end > s->vaddr) return true;
    }
    return false;
}

DWORD mem_virtual_alloc(DWORD lpAddress, SIZE_T dwSize, DWORD flAllocationType, DWORD flProtect)
{
    (void)flAllocationType;
    if (dwSize == 0 || !g_mem.arena) return 0;

    /* Clamp oversized requests for small fixed-purpose regions (like 64KB thunks -> 4KB) */
    DWORD size_aligned = align_up((DWORD)dwSize, PAGE_SIZE_4K);
    if (lpAddress == 0x70000000u && size_aligned > 0x2000u) {
        size_aligned = 0x2000u; /* 8 KB fits 1024 x 8-byte HLE thunks */
    }
    if (lpAddress == 0x7F000000u && size_aligned > 0x2000u) {
        size_aligned = 0x2000u; /* TEB/PEB */
    }
    if (lpAddress == 0x7FFE0000u && size_aligned > 0x1000u) {
        size_aligned = 0x1000u; /* KUSER_SHARED_DATA */
    }

    /* Check if requested address already belongs to an existing segment (re-commit) */
    if (lpAddress != 0) {
        for (int i = 0; i < WIN32_MAX_SEGMENTS; i++) {
            Win32Segment *s = &g_mem.segs[i];
            if (s->in_use && lpAddress >= s->vaddr && (lpAddress + size_aligned) <= (s->vaddr + s->size)) {
                return lpAddress;
            }
        }
    }

    if (g_mem.arena_used + size_aligned > g_mem.max_commit_limit) {
        return 0; /* Graceful OOM -> ERROR_NOT_ENOUGH_MEMORY */
    }

    int slot = -1;
    for (int i = 0; i < WIN32_MAX_SEGMENTS; i++) {
        if (!g_mem.segs[i].in_use) { slot = i; break; }
    }
    if (slot < 0) return 0;

    DWORD target = lpAddress ? (lpAddress & ~(PAGE_SIZE_4K - 1u)) : 0;
    if (target == 0 || range_overlaps(target, size_aligned)) {
        DWORD cand = align_up(g_mem.next_free_search, ALLOCATION_GRANULARITY);
        while (cand < 0x6F000000u && range_overlaps(cand, size_aligned)) {
            cand += ALLOCATION_GRANULARITY;
        }
        if (cand >= 0x6F000000u) return 0;
        target = cand;
        g_mem.next_free_search = align_up(target + size_aligned, ALLOCATION_GRANULARITY);
    }

    uint8_t *host = g_mem.arena + g_mem.arena_used;
    memset(host, 0, size_aligned);
    g_mem.arena_used += size_aligned;
    g_mem.current_committed += size_aligned;

    g_mem.segs[slot].vaddr    = target;
    g_mem.segs[slot].size     = size_aligned;
    g_mem.segs[slot].host_ptr = host;
    g_mem.segs[slot].protect  = flProtect;
    g_mem.segs[slot].in_use   = true;
    return target;
}

BOOL mem_virtual_free(DWORD lpAddress, SIZE_T dwSize, DWORD dwFreeType)
{
    (void)dwSize; (void)dwFreeType;
    for (int i = 0; i < WIN32_MAX_SEGMENTS; i++) {
        Win32Segment *s = &g_mem.segs[i];
        if (s->in_use && s->vaddr == lpAddress) {
            if (g_mem.current_committed >= s->size) {
                g_mem.current_committed -= s->size;
            }
            s->in_use = false;
            return TRUE;
        }
    }
    return TRUE;
}

BOOL mem_virtual_protect(DWORD lpAddress, SIZE_T dwSize, DWORD flNewProtect, DWORD *lpflOldProtect)
{
    (void)dwSize;
    for (int i = 0; i < WIN32_MAX_SEGMENTS; i++) {
        Win32Segment *s = &g_mem.segs[i];
        if (s->in_use && lpAddress >= s->vaddr && lpAddress < (s->vaddr + s->size)) {
            if (lpflOldProtect) *lpflOldProtect = s->protect;
            s->protect = flNewProtect;
            return TRUE;
        }
    }
    return FALSE;
}

SIZE_T mem_virtual_query(DWORD lpAddress, MEMORY_BASIC_INFORMATION *lpBuffer, SIZE_T dwLength)
{
    if (!lpBuffer || dwLength < sizeof(MEMORY_BASIC_INFORMATION)) return 0;
    memset(lpBuffer, 0, sizeof(*lpBuffer));
    for (int i = 0; i < WIN32_MAX_SEGMENTS; i++) {
        Win32Segment *s = &g_mem.segs[i];
        if (s->in_use && lpAddress >= s->vaddr && lpAddress < (s->vaddr + s->size)) {
            lpBuffer->BaseAddress = s->vaddr;
            lpBuffer->AllocationBase = s->vaddr;
            lpBuffer->AllocationProtect = s->protect;
            lpBuffer->RegionSize = s->size;
            lpBuffer->State = MEM_COMMIT;
            lpBuffer->Protect = s->protect;
            lpBuffer->Type = MEM_PRIVATE;
            return sizeof(MEMORY_BASIC_INFORMATION);
        }
    }
    return 0;
}

bool mem_read(DWORD vaddr, void *dst, size_t size)
{
    uint8_t *out = (uint8_t *)dst;
    for (size_t i = 0; i < size; i++) {
        uint8_t *p = (uint8_t *)mem_to_host(vaddr + (DWORD)i);
        if (!p) return false;
        out[i] = *p;
    }
    return true;
}

bool mem_write(DWORD vaddr, const void *src, size_t size)
{
    const uint8_t *in = (const uint8_t *)src;
    for (size_t i = 0; i < size; i++) {
        uint8_t *p = (uint8_t *)mem_to_host(vaddr + (DWORD)i);
        if (!p) return false;
        *p = in[i];
    }
    return true;
}

uint8_t mem_read_u8(DWORD vaddr)
{
    uint8_t *p = (uint8_t *)mem_to_host(vaddr);
    return p ? *p : 0;
}

uint16_t mem_read_u16(DWORD vaddr)
{
    uint8_t *p = (uint8_t *)mem_to_host(vaddr);
    if (!p) return 0;
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

uint32_t mem_read_u32(DWORD vaddr)
{
    uint8_t *p = (uint8_t *)mem_to_host(vaddr);
    if (!p) return 0;
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

void mem_write_u8(DWORD vaddr, uint8_t val)
{
    uint8_t *p = (uint8_t *)mem_to_host(vaddr);
    if (p) *p = val;
}

void mem_write_u16(DWORD vaddr, uint16_t val)
{
    uint8_t *p = (uint8_t *)mem_to_host(vaddr);
    if (p) {
        p[0] = (uint8_t)(val & 0xFF);
        p[1] = (uint8_t)(val >> 8);
    }
}

void mem_write_u32(DWORD vaddr, uint32_t val)
{
    uint8_t *p = (uint8_t *)mem_to_host(vaddr);
    if (p) {
        p[0] = (uint8_t)(val & 0xFF);
        p[1] = (uint8_t)((val >> 8) & 0xFF);
        p[2] = (uint8_t)((val >> 16) & 0xFF);
        p[3] = (uint8_t)((val >> 24) & 0xFF);
    }
}
