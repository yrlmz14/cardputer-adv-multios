#include "linux_hle.h"
#include "hal_cardputer.h"
#include "jev_engine.h"
#include <string.h>
#include <stdio.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>
#include <errno.h>

static void term_bmp_row_cb(uint16_t y, uint16_t *rgb565_320, void *ctx)
{
    (void)ctx;
    hal_term_render_scanline(y, rgb565_320);
}

/* Linux i386 errno values */
#define LINUX_EPERM     1
#define LINUX_ENOENT    2
#define LINUX_EIO       5
#define LINUX_EBADF     9
#define LINUX_ENOMEM    12
#define LINUX_EACCES    13
#define LINUX_EFAULT    14
#define LINUX_ENOTDIR   20
#define LINUX_EINVAL    22
#define LINUX_EMFILE    24
#define LINUX_ENOTTY    25
#define LINUX_ERANGE    34
#define LINUX_ENOSYS    38

/* Linux open flags */
#define LINUX_O_ACCMODE 0x0003
#define LINUX_O_RDONLY  0x0000
#define LINUX_O_WRONLY  0x0001
#define LINUX_O_RDWR    0x0002
#define LINUX_O_CREAT   0x0040
#define LINUX_O_TRUNC   0x0200
#define LINUX_O_APPEND  0x0400
#define LINUX_O_DIR     0x10000

/* Linux ioctl numbers */
#define LINUX_TCGETS        0x5401
#define LINUX_TIOCGWINSZ    0x5413
#define LINUX_FBIOGET_VSCR  0x4600
#define CARDPUTER_FB_SCANLINE_IOCTL 0x46F0

static int32_t map_errno(int host_err)
{
    switch (host_err) {
        case ENOENT: return -LINUX_ENOENT;
        case EACCES: return -LINUX_EACCES;
        case EBADF:  return -LINUX_EBADF;
        case ENOMEM: return -LINUX_ENOMEM;
        case ENOTDIR:return -LINUX_ENOTDIR;
        case EINVAL: return -LINUX_EINVAL;
        default:     return -LINUX_EIO;
    }
}
#ifndef LINUX_EIO
#define LINUX_EIO 5
#endif

void linux_hle_init(linux_hle_ctx_t *ctx, guest_mem_map_t *mem)
{
    memset(ctx, 0, sizeof(*ctx));
    ctx->fds[0].type = FD_STDIN;
    ctx->fds[1].type = FD_STDOUT;
    ctx->fds[2].type = FD_STDERR;
    strncpy(ctx->cwd, "/sd", HLE_PATH_MAX - 1);
    ctx->mmap_cursor = mem ? mem->mmap_top : 0;
}

void linux_hle_cleanup(linux_hle_ctx_t *ctx)
{
    for (int i = 3; i < HLE_MAX_FDS; i++) {
        if (ctx->fds[i].type == FD_HOST_FILE && ctx->fds[i].handle) {
            fclose((FILE *)ctx->fds[i].handle);
        } else if (ctx->fds[i].type == FD_HOST_DIR && ctx->fds[i].handle) {
            closedir((DIR *)ctx->fds[i].handle);
        }
        ctx->fds[i].type = FD_NONE;
        ctx->fds[i].handle = NULL;
    }
}

static int alloc_fd(linux_hle_ctx_t *ctx)
{
    for (int i = 3; i < HLE_MAX_FDS; i++) {
        if (ctx->fds[i].type == FD_NONE) {
            memset(&ctx->fds[i], 0, sizeof(hle_fd_t));
            return i;
        }
    }
    return -1;
}

static bool read_guest_cstr(const guest_mem_map_t *mem, uint32_t vaddr, char *out, size_t max_len)
{
    bool ok = true;
    size_t i = 0;
    while (i + 1 < max_len) {
        uint8_t c = guest_read8(mem, vaddr + (uint32_t)i, &ok);
        if (!ok) return false;
        out[i] = (char)c;
        if (c == '\0') return true;
        i++;
    }
    out[max_len - 1] = '\0';
    return true;
}

static void resolve_path(const linux_hle_ctx_t *ctx, const char *in_path, char *out_path, size_t max_len)
{
    if (in_path[0] == '/') {
        strncpy(out_path, in_path, max_len - 1);
        out_path[max_len - 1] = '\0';
    } else if (strcmp(in_path, ".") == 0) {
        strncpy(out_path, ctx->cwd, max_len - 1);
        out_path[max_len - 1] = '\0';
    } else {
        size_t cwd_len = strlen(ctx->cwd);
        if (cwd_len > 0 && ctx->cwd[cwd_len - 1] == '/') {
            snprintf(out_path, max_len, "%s%s", ctx->cwd, in_path);
        } else {
            snprintf(out_path, max_len, "%s/%s", ctx->cwd, in_path);
        }
    }
}

static int32_t hle_write_fd(linux_hle_ctx_t *ctx, guest_mem_map_t *mem, int fd, uint32_t buf_va, uint32_t count)
{
    if (fd < 0 || fd >= HLE_MAX_FDS || ctx->fds[fd].type == FD_NONE) return -LINUX_EBADF;
    if (count == 0) return 0;

    const char *src = (const char *)guest_vaddr_to_host(mem, buf_va, count, false);
    if (!src) return -LINUX_EFAULT;

    hle_fd_t *f = &ctx->fds[fd];
    switch (f->type) {
        case FD_STDOUT:
        case FD_STDERR:
            hal_term_write(src, count);
            return (int32_t)count;
        case FD_DEV_NULL:
        case FD_DEV_ZERO:
            return (int32_t)count;
        case FD_HOST_FILE: {
            size_t n = fwrite(src, 1, count, (FILE *)f->handle);
            if (n == 0 && ferror((FILE *)f->handle)) return -LINUX_EIO;
            return (int32_t)n;
        }
        default:
            return -LINUX_EBADF;
    }
}

static int32_t hle_open_path(linux_hle_ctx_t *ctx, const char *raw_path, int32_t flags)
{
    int fd = alloc_fd(ctx);
    if (fd < 0) return -LINUX_EMFILE;

    hle_fd_t *f = &ctx->fds[fd];
    f->flags = flags;

    /* Virtual devices */
    if (strcmp(raw_path, "/dev/null") == 0) {
        f->type = FD_DEV_NULL;
        return fd;
    }
    if (strcmp(raw_path, "/dev/zero") == 0) {
        f->type = FD_DEV_ZERO;
        return fd;
    }
    if (strcmp(raw_path, "/dev/urandom") == 0 || strcmp(raw_path, "/dev/random") == 0) {
        f->type = FD_DEV_URANDOM;
        return fd;
    }
    if (strcmp(raw_path, "/dev/fb0") == 0) {
        f->type = FD_DEV_FB0;
        return fd;
    }

    char resolved[HLE_PATH_MAX];
    resolve_path(ctx, raw_path, resolved, sizeof(resolved));
    strncpy(f->path, resolved, HLE_PATH_MAX - 1);

    /* Try directory first if O_DIRECTORY or read-only */
    int acc = flags & LINUX_O_ACCMODE;
    if ((flags & LINUX_O_DIR) || acc == LINUX_O_RDONLY) {
        struct stat st;
        if (stat(resolved, &st) == 0 && S_ISDIR(st.st_mode)) {
            DIR *d = opendir(resolved);
            if (!d) return map_errno(errno);
            f->type = FD_HOST_DIR;
            f->handle = d;
            return fd;
        }
        if (flags & LINUX_O_DIR) {
            return -LINUX_ENOTDIR;
        }
    }

    const char *mode = "rb";
    if (acc == LINUX_O_WRONLY) {
        if (flags & LINUX_O_APPEND) mode = "ab";
        else if (flags & LINUX_O_CREAT) mode = "wb";
        else mode = "r+b";
    } else if (acc == LINUX_O_RDWR) {
        if (flags & LINUX_O_TRUNC) mode = "w+b";
        else if (flags & LINUX_O_APPEND) mode = "a+b";
        else mode = "r+b";
    }

    FILE *fp = fopen(resolved, mode);
    if (!fp && (flags & LINUX_O_CREAT) && acc == LINUX_O_RDWR) {
        fp = fopen(resolved, "w+b");
    }
    if (!fp) {
        return map_errno(errno);
    }

    f->type = FD_HOST_FILE;
    f->handle = fp;
    return fd;
}

static void fill_linux_stat64(guest_mem_map_t *mem, uint32_t statbuf_va, const struct stat *st, bool *ok)
{
    uint8_t *dst = (uint8_t *)guest_vaddr_to_host(mem, statbuf_va, 96, true);
    if (!dst) { *ok = false; return; }
    memset(dst, 0, 96);

    /* Linux i386 struct stat64 layout (96 bytes) */
    uint32_t mode = (uint32_t)st->st_mode;
    uint32_t size_lo = (uint32_t)(st->st_size & 0xFFFFFFFFu);
    uint32_t size_hi = (uint32_t)(((uint64_t)st->st_size) >> 32);
    uint32_t ino_lo = (uint32_t)(st->st_ino & 0xFFFFFFFFu);

    guest_write32(mem, statbuf_va + 12, ino_lo, ok);      /* __st_ino */
    guest_write32(mem, statbuf_va + 16, mode, ok);        /* st_mode */
    guest_write32(mem, statbuf_va + 20, (uint32_t)st->st_nlink, ok);
    guest_write32(mem, statbuf_va + 44, size_lo, ok);     /* st_size low */
    guest_write32(mem, statbuf_va + 48, size_hi, ok);     /* st_size high */
    guest_write32(mem, statbuf_va + 52, 4096, ok);        /* st_blksize */
    guest_write32(mem, statbuf_va + 56, (size_lo + 511) / 512, ok); /* st_blocks */
    guest_write32(mem, statbuf_va + 64, (uint32_t)st->st_mtime, ok);
    guest_write32(mem, statbuf_va + 72, (uint32_t)st->st_mtime, ok);
    guest_write32(mem, statbuf_va + 80, (uint32_t)st->st_ctime, ok);
    guest_write32(mem, statbuf_va + 88, ino_lo, ok);      /* st_ino low */
}

void linux_syscall_dispatch(cpu_state_t *cpu)
{
    linux_hle_ctx_t *ctx = (linux_hle_ctx_t *)cpu->hle_ctx;
    guest_mem_map_t *mem = cpu->mem;
    uint32_t nr = cpu->eax;
    int32_t ret = -LINUX_ENOSYS;

    switch (nr) {
        case SYS_exit:
        case SYS_exit_group:
            cpu->exit_code = (int32_t)cpu->ebx;
            cpu->running = false;
            ret = 0;
            break;

        case SYS_getpid:
            ret = 100;
            break;

        case SYS_getuid:
            ret = 0;
            break;

        case SYS_brk: {
            uint32_t new_brk = cpu->ebx;
            if (new_brk != 0 && new_brk >= mem->brk_start && new_brk < mem->mmap_top - 256u) {
                if (new_brk > mem->brk_cur) {
                    void *p = guest_vaddr_to_host(mem, mem->brk_cur, new_brk - mem->brk_cur, true);
                    if (p) memset(p, 0, new_brk - mem->brk_cur);
                }
                mem->brk_cur = new_brk;
            }
            ret = (int32_t)mem->brk_cur;
            break;
        }

        case SYS_mmap2: {
            /* ebx=addr, ecx=len, edx=prot, esi=flags, edi=fd, ebp=pgoffset */
            uint32_t len = cpu->ecx;
            uint32_t flags = cpu->esi;
            int32_t  fd = (int32_t)cpu->edi;
            if (len == 0) { ret = -LINUX_EINVAL; break; }
            if (!(flags & 0x20) && fd != -1) { ret = -LINUX_ENOSYS; break; } /* MAP_ANONYMOUS only */
            uint32_t aligned_len = (len + 15u) & ~15u;
            if (mem->mmap_top - aligned_len <= mem->brk_cur + 256u) {
                ret = -LINUX_ENOMEM;
                break;
            }
            mem->mmap_top -= aligned_len;
            void *p = guest_vaddr_to_host(mem, mem->mmap_top, aligned_len, true);
            if (p) memset(p, 0, aligned_len);
            ret = (int32_t)mem->mmap_top;
            break;
        }

        case SYS_munmap:
            ret = 0;
            break;

        case SYS_set_thread_area: {
            uint32_t u_info_va = cpu->ebx;
            bool ok = true;
            uint32_t entry_num = guest_read32(mem, u_info_va, &ok);
            uint32_t base_addr = guest_read32(mem, u_info_va + 4, &ok);
            if (!ok) { ret = -LINUX_EFAULT; break; }
            if (entry_num == 0xFFFFFFFFu) {
                guest_write32(mem, u_info_va, 6, &ok);
            }
            cpu->gs_base = base_addr;
            ret = ok ? 0 : -LINUX_EFAULT;
            break;
        }

        case SYS_read: {
            int fd = (int)cpu->ebx;
            uint32_t buf_va = cpu->ecx;
            uint32_t count = cpu->edx;
            if (fd < 0 || fd >= HLE_MAX_FDS || ctx->fds[fd].type == FD_NONE) {
                ret = -LINUX_EBADF;
                break;
            }
            if (count == 0) { ret = 0; break; }
            uint8_t *dst = (uint8_t *)guest_vaddr_to_host(mem, buf_va, count, true);
            if (!dst) { ret = -LINUX_EFAULT; break; }

            hle_fd_t *f = &ctx->fds[fd];
            if (f->type == FD_STDIN) {
                int n = hal_kbd_read(dst, count, 0xFFFFFFFFu);
                if (n > 0 && dst[0] == ADV_KEY_HOTKEY_JEV) {
                    hal_kbd_clear_hotkeys();
                    char jcmd[48];
                    if (jev_run_hud_assistant(JEV_DOMAIN_LINUX, jcmd, sizeof(jcmd)) && jcmd[0]) {
                        size_t jlen = strlen(jcmd);
                        if (jlen + 1 < sizeof(jcmd)) {
                            jcmd[jlen] = '\n';
                            jcmd[jlen + 1] = '\0';
                            jlen++;
                        }
                        size_t take = (count < jlen) ? count : jlen;
                        memcpy(dst, jcmd, take);
                        if (jlen > take) hal_kbd_inject_str(jcmd + take);
                        ret = (int32_t)take;
                    } else {
                        dst[0] = '\n';
                        ret = 1;
                    }
                    hal_hud_status("Linux i386 HLE", "mini_sh.elf", "Arena: 160 KB SRAM + XIP", "Type 'exit' or Fn+Esc");
                } else if (n > 0 && dst[0] == ADV_KEY_HOTKEY_SHOT) {
                    char spath[80];
                    bool ok = hal_screenshot_auto_sd(term_bmp_row_cb, NULL, spath, sizeof(spath));
                    hal_hud_status("Linux Screenshot", ok ? "Saved BMP!" : "Capture Failed",
                                   ok ? spath : "Check microSD", "Fn+J:Jev | Fn+Esc:Menu");
                    dst[0] = '\n';
                    ret = 1;
                } else if (n > 0 && dst[0] == ADV_KEY_HOTKEY_MENU) {
                    ret = 0; /* Clean EOF back to Multi-OS Menu */
                } else {
                    ret = (n >= 0) ? n : -LINUX_EIO;
                }
            } else if (f->type == FD_DEV_NULL) {
                ret = 0;
            } else if (f->type == FD_DEV_ZERO) {
                memset(dst, 0, count);
                ret = (int32_t)count;
            } else if (f->type == FD_DEV_URANDOM) {
                hal_get_random(dst, count);
                ret = (int32_t)count;
            } else if (f->type == FD_HOST_FILE) {
                size_t n = fread(dst, 1, count, (FILE *)f->handle);
                ret = (int32_t)n;
            } else {
                ret = -LINUX_EBADF;
            }
            break;
        }

        case SYS_write:
            ret = hle_write_fd(ctx, mem, (int)cpu->ebx, cpu->ecx, cpu->edx);
            break;

        case SYS_writev: {
            int fd = (int)cpu->ebx;
            uint32_t iov_va = cpu->ecx;
            uint32_t iovcnt = cpu->edx;
            int32_t total = 0;
            bool ok = true;
            for (uint32_t i = 0; i < iovcnt; i++) {
                uint32_t base = guest_read32(mem, iov_va + i * 8u, &ok);
                uint32_t len  = guest_read32(mem, iov_va + i * 8u + 4u, &ok);
                if (!ok) { total = -LINUX_EFAULT; break; }
                int32_t w = hle_write_fd(ctx, mem, fd, base, len);
                if (w < 0) { total = w; break; }
                total += w;
            }
            ret = total;
            break;
        }

        case SYS_open: {
            char path[HLE_PATH_MAX];
            if (!read_guest_cstr(mem, cpu->ebx, path, sizeof(path))) {
                ret = -LINUX_EFAULT;
                break;
            }
            ret = hle_open_path(ctx, path, (int32_t)cpu->ecx);
            break;
        }

        case SYS_openat: {
            /* ebx=dirfd, ecx=pathname, edx=flags, esi=mode */
            char path[HLE_PATH_MAX];
            if (!read_guest_cstr(mem, cpu->ecx, path, sizeof(path))) {
                ret = -LINUX_EFAULT;
                break;
            }
            ret = hle_open_path(ctx, path, (int32_t)cpu->edx);
            break;
        }

        case SYS_close: {
            int fd = (int)cpu->ebx;
            if (fd < 0 || fd >= HLE_MAX_FDS || ctx->fds[fd].type == FD_NONE) {
                ret = -LINUX_EBADF;
                break;
            }
            if (fd >= 3) {
                if (ctx->fds[fd].type == FD_HOST_FILE && ctx->fds[fd].handle) {
                    fclose((FILE *)ctx->fds[fd].handle);
                } else if (ctx->fds[fd].type == FD_HOST_DIR && ctx->fds[fd].handle) {
                    closedir((DIR *)ctx->fds[fd].handle);
                }
                ctx->fds[fd].type = FD_NONE;
                ctx->fds[fd].handle = NULL;
            }
            ret = 0;
            break;
        }

        case SYS_lseek: {
            int fd = (int)cpu->ebx;
            int32_t off = (int32_t)cpu->ecx;
            int whence = (int)cpu->edx;
            if (fd < 3 || fd >= HLE_MAX_FDS || ctx->fds[fd].type != FD_HOST_FILE) {
                ret = -LINUX_EBADF;
                break;
            }
            FILE *fp = (FILE *)ctx->fds[fd].handle;
            if (fseek(fp, off, whence) != 0) {
                ret = map_errno(errno);
            } else {
                ret = (int32_t)ftell(fp);
            }
            break;
        }

        case SYS__llseek: {
            int fd = (int)cpu->ebx;
            uint32_t off_hi = cpu->ecx;
            uint32_t off_lo = cpu->edx;
            uint32_t res_va = cpu->esi;
            int whence = (int)cpu->edi;
            if (fd < 3 || fd >= HLE_MAX_FDS || ctx->fds[fd].type != FD_HOST_FILE) {
                ret = -LINUX_EBADF;
                break;
            }
            FILE *fp = (FILE *)ctx->fds[fd].handle;
            long off = (long)(((uint64_t)off_hi << 32) | off_lo);
            if (fseek(fp, off, whence) != 0) {
                ret = map_errno(errno);
            } else {
                long pos = ftell(fp);
                bool ok = true;
                guest_write32(mem, res_va, (uint32_t)pos, &ok);
                guest_write32(mem, res_va + 4, 0, &ok);
                ret = ok ? 0 : -LINUX_EFAULT;
            }
            break;
        }

        case SYS_ioctl: {
            int fd = (int)cpu->ebx;
            uint32_t req = cpu->ecx;
            uint32_t arg = cpu->edx;
            if (fd < 0 || fd >= HLE_MAX_FDS || ctx->fds[fd].type == FD_NONE) {
                ret = -LINUX_EBADF;
                break;
            }
            if (req == LINUX_TIOCGWINSZ) {
                bool ok = true;
                guest_write16(mem, arg + 0, CARDPUTER_TERM_ROWS, &ok);
                guest_write16(mem, arg + 2, CARDPUTER_TERM_COLS, &ok);
                guest_write16(mem, arg + 4, CARDPUTER_LCD_WIDTH, &ok);
                guest_write16(mem, arg + 6, CARDPUTER_LCD_HEIGHT, &ok);
                ret = ok ? 0 : -LINUX_EFAULT;
            } else if (req == LINUX_TCGETS) {
                ret = 0;
            } else if (ctx->fds[fd].type == FD_DEV_FB0 && req == CARDPUTER_FB_SCANLINE_IOCTL) {
                /* arg -> struct { uint16_t y; uint16_t pad; uint32_t pixels_va; } */
                bool ok = true;
                uint16_t y = guest_read16(mem, arg, &ok);
                uint32_t px_va = guest_read32(mem, arg + 4, &ok);
                const uint16_t *px = (const uint16_t *)guest_vaddr_to_host(
                    mem, px_va, CARDPUTER_LCD_WIDTH * 2u, false);
                if (!ok || !px) { ret = -LINUX_EFAULT; break; }
                hal_lcd_blit_scanline(y, px);
                ret = 0;
            } else {
                ret = -LINUX_ENOTTY;
            }
            break;
        }

        case SYS_getdents64: {
            int fd = (int)cpu->ebx;
            uint32_t dirp_va = cpu->ecx;
            uint32_t count = cpu->edx;
            if (fd < 3 || fd >= HLE_MAX_FDS || ctx->fds[fd].type != FD_HOST_DIR) {
                ret = -LINUX_EBADF;
                break;
            }
            DIR *d = (DIR *)ctx->fds[fd].handle;
            uint32_t pos = 0;
            bool ok = true;
            while (pos + 24u < count) {
                struct dirent *ent = readdir(d);
                if (!ent) break;
                size_t namelen = strlen(ent->d_name);
                uint16_t reclen = (uint16_t)((19u + namelen + 1u + 7u) & ~7u);
                if (pos + reclen > count) {
                    /* Rewind not always supported on FatFs; stop before overflow */
                    break;
                }
                uint32_t entry_va = dirp_va + pos;
                uint8_t *dst = (uint8_t *)guest_vaddr_to_host(mem, entry_va, reclen, true);
                if (!dst) { ok = false; break; }
                memset(dst, 0, reclen);

                guest_write32(mem, entry_va + 0, (uint32_t)ent->d_ino + 1u, &ok); /* d_ino lo */
                guest_write32(mem, entry_va + 8, pos + reclen, &ok);              /* d_off lo */
                guest_write16(mem, entry_va + 16, reclen, &ok);                   /* d_reclen */
                uint8_t dtype = (ent->d_type == DT_DIR) ? 4 : 8;
                guest_write8(mem, entry_va + 18, dtype, &ok);                     /* d_type */
                memcpy(dst + 19, ent->d_name, namelen + 1u);
                pos += reclen;
            }
            ret = ok ? (int32_t)pos : -LINUX_EFAULT;
            break;
        }

        case SYS_stat64: {
            char path[HLE_PATH_MAX], resolved[HLE_PATH_MAX];
            if (!read_guest_cstr(mem, cpu->ebx, path, sizeof(path))) {
                ret = -LINUX_EFAULT;
                break;
            }
            resolve_path(ctx, path, resolved, sizeof(resolved));
            struct stat st;
            if (stat(resolved, &st) != 0) {
                ret = map_errno(errno);
                break;
            }
            bool ok = true;
            fill_linux_stat64(mem, cpu->ecx, &st, &ok);
            ret = ok ? 0 : -LINUX_EFAULT;
            break;
        }

        case SYS_fstat64: {
            int fd = (int)cpu->ebx;
            if (fd < 0 || fd >= HLE_MAX_FDS || ctx->fds[fd].type == FD_NONE) {
                ret = -LINUX_EBADF;
                break;
            }
            struct stat st;
            memset(&st, 0, sizeof(st));
            if (ctx->fds[fd].type == FD_HOST_FILE || ctx->fds[fd].type == FD_HOST_DIR) {
                if (stat(ctx->fds[fd].path, &st) != 0) {
                    ret = map_errno(errno);
                    break;
                }
            } else {
                st.st_mode = 0020666; /* S_IFCHR */
            }
            bool ok = true;
            fill_linux_stat64(mem, cpu->ecx, &st, &ok);
            ret = ok ? 0 : -LINUX_EFAULT;
            break;
        }

        case SYS_getcwd: {
            uint32_t buf_va = cpu->ebx;
            uint32_t size = cpu->ecx;
            size_t len = strlen(ctx->cwd) + 1u;
            if (len > size) { ret = -LINUX_ERANGE; break; }
            void *dst = guest_vaddr_to_host(mem, buf_va, (uint32_t)len, true);
            if (!dst) { ret = -LINUX_EFAULT; break; }
            memcpy(dst, ctx->cwd, len);
            ret = (int32_t)len;
            break;
        }

        case SYS_chdir: {
            char path[HLE_PATH_MAX], resolved[HLE_PATH_MAX];
            if (!read_guest_cstr(mem, cpu->ebx, path, sizeof(path))) {
                ret = -LINUX_EFAULT;
                break;
            }
            resolve_path(ctx, path, resolved, sizeof(resolved));
            struct stat st;
            if (stat(resolved, &st) != 0) {
                ret = map_errno(errno);
                break;
            }
            if (!S_ISDIR(st.st_mode)) {
                ret = -LINUX_ENOTDIR;
                break;
            }
            strncpy(ctx->cwd, resolved, HLE_PATH_MAX - 1);
            ctx->cwd[HLE_PATH_MAX - 1] = '\0';
            ret = 0;
            break;
        }

        case SYS_clock_gettime: {
            uint64_t sec = 0;
            uint32_t nsec = 0;
            hal_clock_gettime(&sec, &nsec);
            bool ok = true;
            guest_write32(mem, cpu->ecx, (uint32_t)sec, &ok);
            guest_write32(mem, cpu->ecx + 4, nsec, &ok);
            ret = ok ? 0 : -LINUX_EFAULT;
            break;
        }

        case SYS_nanosleep: {
            bool ok = true;
            uint32_t sec  = guest_read32(mem, cpu->ebx, &ok);
            uint32_t nsec = guest_read32(mem, cpu->ebx + 4, &ok);
            if (!ok) { ret = -LINUX_EFAULT; break; }
            hal_sleep_ns((uint64_t)sec * 1000000000ULL + (uint64_t)nsec);
            if (cpu->ecx != 0) {
                guest_write32(mem, cpu->ecx, 0, &ok);
                guest_write32(mem, cpu->ecx + 4, 0, &ok);
            }
            ret = 0;
            break;
        }

        case 10: { /* SYS_unlink */
            char gpath[128], hpath[256];
            if (!read_guest_cstr(mem, cpu->ebx, gpath, sizeof(gpath))) { ret = -LINUX_EFAULT; break; }
            resolve_path(ctx, gpath, hpath, sizeof(hpath));
            ret = (unlink(hpath) == 0) ? 0 : -LINUX_ENOENT;
            break;
        }

        case 39: { /* SYS_mkdir */
            char gpath[128], hpath[256];
            if (!read_guest_cstr(mem, cpu->ebx, gpath, sizeof(gpath))) { ret = -LINUX_EFAULT; break; }
            resolve_path(ctx, gpath, hpath, sizeof(hpath));
            ret = (mkdir(hpath, 0775) == 0) ? 0 : -LINUX_EIO;
            break;
        }

        case 122: { /* SYS_uname (old_utsname: 5 * 65 bytes) */
            uint8_t *dst = (uint8_t *)guest_vaddr_to_host(mem, cpu->ebx, 325, true);
            if (!dst) { ret = -LINUX_EFAULT; break; }
            memset(dst, 0, 325);
            snprintf((char *)(dst +   0), 65, "Linux");
            snprintf((char *)(dst +  65), 65, "cardputer-adv");
            snprintf((char *)(dst + 130), 65, "5.15.0-hle");
            snprintf((char *)(dst + 195), 65, "#1 ESP32-S3 0-PSRAM");
            snprintf((char *)(dst + 260), 65, "i386");
            ret = 0;
            break;
        }

        case 399: { /* SYS_httpget(host, path, out_buf, out_sz) */
            char host[64], path[96];
            if (!read_guest_cstr(mem, cpu->ebx, host, sizeof(host))) { ret = -LINUX_EFAULT; break; }
            if (cpu->ecx == 0 || !read_guest_cstr(mem, cpu->ecx, path, sizeof(path))) {
                path[0] = '/'; path[1] = '\0';
            }
            uint32_t out_va = cpu->edx;
            uint32_t out_sz = cpu->esi;
            if (out_sz > 1024) out_sz = 1024;
            char *dst = (char *)guest_vaddr_to_host(mem, out_va, out_sz, true);
            if (!dst) { ret = -LINUX_EFAULT; break; }
            ret = hal_wifi_http_get(host, path, dst, out_sz);
            break;
        }

        default:
            ret = -LINUX_ENOSYS;
            break;
    }

    cpu->eax = (uint32_t)ret;
}
