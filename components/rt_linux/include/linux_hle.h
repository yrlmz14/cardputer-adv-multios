#ifndef LINUX_HLE_H
#define LINUX_HLE_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "cpu_core.h"

#ifdef __cplusplus
extern "C" {
#endif

#define HLE_MAX_FDS     16
#define HLE_PATH_MAX    128

/* Linux i386 Syscall Numbers */
#define SYS_exit            1
#define SYS_read            3
#define SYS_write           4
#define SYS_open            5
#define SYS_close           6
#define SYS_chdir           12
#define SYS_lseek           19
#define SYS_getpid          20
#define SYS_getuid          24
#define SYS_brk             45
#define SYS_ioctl           54
#define SYS_munmap          91
#define SYS__llseek         140
#define SYS_writev          146
#define SYS_nanosleep       162
#define SYS_getcwd          183
#define SYS_mmap2           192
#define SYS_stat64          195
#define SYS_fstat64         197
#define SYS_getdents64      220
#define SYS_set_thread_area 243
#define SYS_exit_group      252
#define SYS_clock_gettime   265
#define SYS_openat          295

typedef enum {
    FD_NONE = 0,
    FD_STDIN,
    FD_STDOUT,
    FD_STDERR,
    FD_DEV_NULL,
    FD_DEV_ZERO,
    FD_DEV_URANDOM,
    FD_DEV_FB0,
    FD_HOST_FILE,
    FD_HOST_DIR
} hle_fd_type_t;

typedef struct {
    hle_fd_type_t type;
    int32_t       flags;
    uint32_t      offset;
    void         *handle;   /* FILE* or DIR* for /sd FatFs (or host POSIX) */
    char          path[HLE_PATH_MAX];
} hle_fd_t;

typedef struct {
    hle_fd_t fds[HLE_MAX_FDS];
    char     cwd[HLE_PATH_MAX];
    uint32_t mmap_cursor;   /* Bump allocator inside arena for anonymous mmap2 */
} linux_hle_ctx_t;

/* Initialize HLE context (zero-allocation, binds fd 0/1/2) */
void linux_hle_init(linux_hle_ctx_t *ctx, guest_mem_map_t *mem);

/* Cleanup any open host file/dir descriptors */
void linux_hle_cleanup(linux_hle_ctx_t *ctx);

/* Dispatch `int 0x80` syscall from CPU state */
void linux_syscall_dispatch(cpu_state_t *cpu);

#ifdef __cplusplus
}
#endif

#endif /* LINUX_HLE_H */
