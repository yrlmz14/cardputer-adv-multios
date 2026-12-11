#ifndef WIN32HLE_MEMORY_H
#define WIN32HLE_MEMORY_H

#include "types.h"
#include <stddef.h>

#define PAGE_SIZE_4K             0x1000
#define ALLOCATION_GRANULARITY   0x10000
#define WIN32_VIRTUAL_SPACE_SIZE 0x80000000ULL
#define DEFAULT_MAX_COMMIT_BYTES (160 * 1024)

#define MEM_COMMIT      0x00001000
#define MEM_RESERVE     0x00002000
#define MEM_DECOMMIT    0x00004000
#define MEM_RELEASE     0x00008000
#define MEM_FREE        0x00010000
#define MEM_PRIVATE     0x00020000
#define MEM_RESET       0x00080000
#define MEM_LARGE_PAGES 0x20000000

#define PAGE_NOACCESS          0x01
#define PAGE_READONLY          0x02
#define PAGE_READWRITE         0x04
#define PAGE_WRITECOPY         0x08
#define PAGE_EXECUTE           0x10
#define PAGE_EXECUTE_READ      0x20
#define PAGE_EXECUTE_READWRITE 0x40

typedef struct {
    DWORD  BaseAddress;
    DWORD  AllocationBase;
    DWORD  AllocationProtect;
    SIZE_T RegionSize;
    DWORD  State;
    DWORD  Protect;
    DWORD  Type;
} MEMORY_BASIC_INFORMATION;

#define WIN32_MAX_SEGMENTS 24

typedef struct {
    DWORD    vaddr;
    DWORD    size;
    uint8_t *host_ptr;
    DWORD    protect;
    bool     in_use;
} Win32Segment;

typedef struct {
    uint8_t      *arena;
    size_t        arena_size;
    size_t        arena_used;
    size_t        current_committed;
    size_t        max_commit_limit;
    DWORD         next_free_search;
    Win32Segment  segs[WIN32_MAX_SEGMENTS];
} MemoryManager;

extern MemoryManager g_mem;

int  win32_mem_init(size_t max_commit_bytes);
void mem_cleanup(void);

void  *mem_to_host(DWORD vaddr);
DWORD  host_to_mem(const void *ptr);

DWORD  mem_virtual_alloc(DWORD lpAddress, SIZE_T dwSize, DWORD flAllocationType, DWORD flProtect);
BOOL   mem_virtual_free(DWORD lpAddress, SIZE_T dwSize, DWORD dwFreeType);
BOOL   mem_virtual_protect(DWORD lpAddress, SIZE_T dwSize, DWORD flNewProtect, DWORD *lpflOldProtect);
SIZE_T mem_virtual_query(DWORD lpAddress, MEMORY_BASIC_INFORMATION *lpBuffer, SIZE_T dwLength);

bool     mem_read(DWORD vaddr, void *dst, size_t size);
bool     mem_write(DWORD vaddr, const void *src, size_t size);
uint8_t  mem_read_u8(DWORD vaddr);
uint16_t mem_read_u16(DWORD vaddr);
uint32_t mem_read_u32(DWORD vaddr);
void     mem_write_u8(DWORD vaddr, uint8_t val);
void     mem_write_u16(DWORD vaddr, uint16_t val);
void     mem_write_u32(DWORD vaddr, uint32_t val);

#endif /* WIN32HLE_MEMORY_H */
