/*
 * mini_sh.c (v2) - Expanded static i386 Linux shell for Cardputer ADV HLE
 * Commands: ls, cat, cp, rm, mkdir, write, hexdump, uname, mem, uptime, echo, pwd, cd, help, exit
 * Compiled with: gcc -m32 -Os -static -nostdlib -ffreestanding -fno-pie -no-pie -Wl,--build-id=none mini_sh.c -o mini_sh.elf
 */
#include <stdint.h>

#define SYS_exit          1
#define SYS_read          3
#define SYS_write         4
#define SYS_open          5
#define SYS_close         6
#define SYS_unlink        10
#define SYS_chdir         12
#define SYS_mkdir         39
#define SYS_brk           45
#define SYS_uname         122
#define SYS_getcwd        183
#define SYS_getdents64    220
#define SYS_clock_gettime 265

#define O_RDONLY          0
#define O_WRONLY          1
#define O_CREAT           0x40
#define O_TRUNC           0x200
#define O_DIRECTORY       0x10000
#define CLOCK_MONOTONIC   1

struct timespec32 { uint32_t tv_sec; uint32_t tv_nsec; };
struct linux_dirent64 {
    uint64_t d_ino; int64_t d_off; uint16_t d_reclen; uint8_t d_type; char d_name[];
};

static inline int32_t syscall1(int32_t nr, int32_t a1) {
    int32_t ret;
    __asm__ volatile("int $0x80" : "=a"(ret) : "a"(nr), "b"(a1) : "memory");
    return ret;
}
static inline int32_t syscall2(int32_t nr, int32_t a1, int32_t a2) {
    int32_t ret;
    __asm__ volatile("int $0x80" : "=a"(ret) : "a"(nr), "b"(a1), "c"(a2) : "memory");
    return ret;
}
static inline int32_t syscall3(int32_t nr, int32_t a1, int32_t a2, int32_t a3) {
    int32_t ret;
    __asm__ volatile("int $0x80" : "=a"(ret) : "a"(nr), "b"(a1), "c"(a2), "d"(a3) : "memory");
    return ret;
}

static uint32_t kstrlen(const char *s) { uint32_t n = 0; while (s[n]) n++; return n; }
static int kstrcmp(const char *a, const char *b) {
    while (*a && (*a == *b)) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}
static void kputs(const char *s) { syscall3(SYS_write, 1, (int32_t)s, (int32_t)kstrlen(s)); }
static void kputc(char c) { syscall3(SYS_write, 1, (int32_t)&c, 1); }

static void kputu32(uint32_t v) {
    char buf[12]; int i = 0;
    if (v == 0) { kputc('0'); return; }
    while (v > 0) { buf[i++] = (char)('0' + (v % 10)); v /= 10; }
    while (i > 0) kputc(buf[--i]);
}
static void kputhex8(uint8_t v) {
    static const char hex[] = "0123456789abcdef";
    kputc(hex[(v >> 4) & 0xF]);
    kputc(hex[v & 0xF]);
}
static void kputhex32(uint32_t v) {
    static const char hex[] = "0123456789abcdef";
    kputs("0x");
    for (int i = 28; i >= 0; i -= 4) kputc(hex[(v >> i) & 0xF]);
}

static int read_line(char *buf, int max_len) {
    int pos = 0;
    while (pos < max_len - 1) {
        char c = 0;
        int32_t n = syscall3(SYS_read, 0, (int32_t)&c, 1);
        if (n <= 0) { if (pos == 0) return -1; break; }
        if (c == '\r' || c == '\n') { kputc('\n'); break; }
        if (c == '\b' || c == 0x7F) {
            if (pos > 0) { pos--; kputs("\b \b"); }
            continue;
        }
        buf[pos++] = c;
        kputc(c);
    }
    buf[pos] = '\0';
    return pos;
}

static void cmd_ls(const char *path) {
    const char *target = (path && *path) ? path : ".";
    int32_t fd = syscall3(SYS_open, (int32_t)target, O_RDONLY | O_DIRECTORY, 0);
    if (fd < 0) { kputs("ls: cannot open "); kputs(target); kputc('\n'); return; }
    uint8_t dbuf[512];
    for (;;) {
        int32_t n = syscall3(SYS_getdents64, fd, (int32_t)dbuf, sizeof(dbuf));
        if (n <= 0) break;
        int32_t off = 0;
        while (off < n) {
            struct linux_dirent64 *d = (struct linux_dirent64 *)(dbuf + off);
            kputs(d->d_type == 4 ? "[DIR] " : "      ");
            kputs(d->d_name);
            kputc('\n');
            off += d->d_reclen;
        }
    }
    syscall1(SYS_close, fd);
}

static void cmd_cat(const char *path) {
    if (!path || !*path) { kputs("usage: cat <file>\n"); return; }
    int32_t fd = syscall3(SYS_open, (int32_t)path, O_RDONLY, 0);
    if (fd < 0) { kputs("cat: cannot open "); kputs(path); kputc('\n'); return; }
    char rbuf[256];
    for (;;) {
        int32_t n = syscall3(SYS_read, fd, (int32_t)rbuf, sizeof(rbuf));
        if (n <= 0) break;
        syscall3(SYS_write, 1, (int32_t)rbuf, n);
    }
    syscall1(SYS_close, fd);
}

static void cmd_cp(char *args) {
    char *dst = args;
    while (*dst && *dst != ' ') dst++;
    if (*dst != ' ') { kputs("usage: cp <src> <dst>\n"); return; }
    *dst++ = '\0';
    while (*dst == ' ') dst++;
    int32_t in_fd = syscall3(SYS_open, (int32_t)args, O_RDONLY, 0);
    if (in_fd < 0) { kputs("cp: open src failed\n"); return; }
    int32_t out_fd = syscall3(SYS_open, (int32_t)dst, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (out_fd < 0) { syscall1(SYS_close, in_fd); kputs("cp: open dst failed\n"); return; }
    char buf[256];
    for (;;) {
        int32_t n = syscall3(SYS_read, in_fd, (int32_t)buf, sizeof(buf));
        if (n <= 0) break;
        syscall3(SYS_write, out_fd, (int32_t)buf, n);
    }
    syscall1(SYS_close, out_fd);
    syscall1(SYS_close, in_fd);
    kputs("cp: ok\n");
}

static void cmd_write(char *args) {
    char *txt = args;
    while (*txt && *txt != ' ') txt++;
    if (*txt != ' ') { kputs("usage: write <file> <text>\n"); return; }
    *txt++ = '\0';
    while (*txt == ' ') txt++;
    int32_t fd = syscall3(SYS_open, (int32_t)args, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) { kputs("write: failed\n"); return; }
    syscall3(SYS_write, fd, (int32_t)txt, (int32_t)kstrlen(txt));
    char nl = '\n';
    syscall3(SYS_write, fd, (int32_t)&nl, 1);
    syscall1(SYS_close, fd);
    kputs("wrote ok\n");
}

static void cmd_hexdump(const char *path) {
    if (!path || !*path) { kputs("usage: hexdump <file>\n"); return; }
    int32_t fd = syscall3(SYS_open, (int32_t)path, O_RDONLY, 0);
    if (fd < 0) { kputs("hexdump: cannot open\n"); return; }
    uint8_t buf[64];
    int32_t n = syscall3(SYS_read, fd, (int32_t)buf, sizeof(buf));
    syscall1(SYS_close, fd);
    for (int32_t i = 0; i < n; i += 8) {
        kputhex8((uint8_t)i); kputs(": ");
        for (int32_t j = 0; j < 8 && i + j < n; j++) { kputhex8(buf[i + j]); kputc(' '); }
        for (int32_t j = 0; j < 8 && i + j < n; j++) {
            uint8_t c = buf[i + j];
            kputc((c >= 32 && c < 127) ? (char)c : '.');
        }
        kputc('\n');
    }
}

static void cmd_uname(void) {
    char uts[325];
    if (syscall1(SYS_uname, (int32_t)uts) == 0) {
        kputs(uts + 0); kputc(' ');
        kputs(uts + 65); kputc(' ');
        kputs(uts + 130); kputc(' ');
        kputs(uts + 260); kputc('\n');
    }
}

static inline int32_t syscall4(int32_t nr, int32_t a1, int32_t a2, int32_t a3, int32_t a4) {
    int32_t ret;
    __asm__ volatile("int $0x80" : "=a"(ret) : "a"(nr), "b"(a1), "c"(a2), "d"(a3), "S"(a4) : "memory");
    return ret;
}

static void cmd_httpget(char *args) {
    if (!args || !*args) { kputs("usage: httpget <host> [path]\n"); return; }
    char *path = args;
    while (*path && *path != ' ') path++;
    if (*path == ' ') { *path++ = '\0'; while (*path == ' ') path++; }
    else path = "/";
    char resp[512];
    int32_t n = syscall4(399, (int32_t)args, (int32_t)path, (int32_t)resp, (int32_t)(sizeof(resp) - 1));
    if (n > 0) {
        resp[n] = '\0';
        kputs(resp);
        if (resp[n - 1] != '\n') kputc('\n');
    } else {
        kputs("httpget: error\n");
    }
}

static void cmd_edit(const char *path) {
    if (!path || !*path) { kputs("usage: edit <file>\n"); return; }
    static char lines[24][64];
    int nlines = 0;

    int32_t fd = syscall3(SYS_open, (int32_t)path, O_RDONLY, 0);
    if (fd >= 0) {
        char buf[256];
        int col = 0;
        for (;;) {
            int32_t n = syscall3(SYS_read, fd, (int32_t)buf, sizeof(buf));
            if (n <= 0) break;
            for (int32_t i = 0; i < n && nlines < 24; i++) {
                if (buf[i] == '\n') {
                    lines[nlines][col] = '\0';
                    nlines++; col = 0;
                } else if (buf[i] != '\r' && col < 62) {
                    lines[nlines][col++] = buf[i];
                }
            }
        }
        if (col > 0 && nlines < 24) { lines[nlines][col] = '\0'; nlines++; }
        syscall1(SYS_close, fd);
    }

    kputs("=== EDIT: "); kputs(path); kputs(" (:p=print :d=del :w=save :q=quit) ===\n");
    char in[64];
    for (;;) {
        kputu32((uint32_t)(nlines + 1)); kputs("> ");
        if (read_line(in, sizeof(in)) < 0) break;
        if (kstrcmp(in, ":q") == 0) break;
        if (kstrcmp(in, ":p") == 0) {
            for (int i = 0; i < nlines; i++) {
                kputu32((uint32_t)(i + 1)); kputs(": "); kputs(lines[i]); kputc('\n');
            }
        } else if (kstrcmp(in, ":d") == 0) {
            if (nlines > 0) nlines--;
        } else if (kstrcmp(in, ":w") == 0) {
            int32_t wfd = syscall3(SYS_open, (int32_t)path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
            if (wfd < 0) { kputs("save failed\n"); }
            else {
                for (int i = 0; i < nlines; i++) {
                    syscall3(SYS_write, wfd, (int32_t)lines[i], (int32_t)kstrlen(lines[i]));
                    char nl = '\n';
                    syscall3(SYS_write, wfd, (int32_t)&nl, 1);
                }
                syscall1(SYS_close, wfd);
                kputs("saved "); kputu32((uint32_t)nlines); kputs(" lines\n");
            }
        } else if (nlines < 24) {
            int k = 0;
            while (in[k] && k < 63) { lines[nlines][k] = in[k]; k++; }
            lines[nlines][k] = '\0';
            nlines++;
        }
    }
}

static void cmd_mem(void) {
    uint32_t cur_brk = (uint32_t)syscall1(SYS_brk, 0);
    uint32_t new_brk = (uint32_t)syscall1(SYS_brk, (int32_t)(cur_brk + 256));
    kputs("brk: "); kputhex32(cur_brk); kputs(" -> "); kputhex32(new_brk); kputc('\n');
}

static void cmd_uptime(void) {
    struct timespec32 ts = {0, 0};
    syscall2(SYS_clock_gettime, CLOCK_MONOTONIC, (int32_t)&ts);
    kputs("uptime: "); kputu32(ts.tv_sec); kputc('.'); kputu32(ts.tv_nsec / 1000000u); kputs("s\n");
}

void _start(void) {
    char line[128];
    kputs("Cardputer-ADV i386 Linux HLE v2\n");
    kputs("Type 'help' for commands.\n");

    for (;;) {
        kputs("$ ");
        int len = read_line(line, sizeof(line));
        if (len < 0) break;

        char *p = line;
        while (*p == ' ') p++;
        if (*p == '\0') continue;

        char *arg = p;
        while (*arg && *arg != ' ') arg++;
        if (*arg == ' ') { *arg++ = '\0'; while (*arg == ' ') arg++; }

        if (kstrcmp(p, "help") == 0) {
            kputs("cmds: ls cat cp rm mkdir write edit httpget hexdump uname mem uptime echo pwd cd exit\n");
        } else if (kstrcmp(p, "echo") == 0) {
            kputs(arg); kputc('\n');
        } else if (kstrcmp(p, "mem") == 0 || kstrcmp(p, "free") == 0) {
            cmd_mem();
        } else if (kstrcmp(p, "uptime") == 0) {
            cmd_uptime();
        } else if (kstrcmp(p, "uname") == 0) {
            cmd_uname();
        } else if (kstrcmp(p, "ls") == 0) {
            cmd_ls(arg);
        } else if (kstrcmp(p, "cat") == 0) {
            cmd_cat(arg);
        } else if (kstrcmp(p, "cp") == 0) {
            cmd_cp(arg);
        } else if (kstrcmp(p, "rm") == 0) {
            if (syscall1(SYS_unlink, (int32_t)arg) == 0) kputs("rm: ok\n");
            else kputs("rm: failed\n");
        } else if (kstrcmp(p, "mkdir") == 0) {
            if (syscall2(SYS_mkdir, (int32_t)arg, 0775) == 0) kputs("mkdir: ok\n");
            else kputs("mkdir: failed\n");
        } else if (kstrcmp(p, "write") == 0) {
            cmd_write(arg);
        } else if (kstrcmp(p, "edit") == 0) {
            cmd_edit(arg);
        } else if (kstrcmp(p, "httpget") == 0) {
            cmd_httpget(arg);
        } else if (kstrcmp(p, "hexdump") == 0) {
            cmd_hexdump(arg);
        } else if (kstrcmp(p, "pwd") == 0) {
            char cwd[128];
            if (syscall2(SYS_getcwd, (int32_t)cwd, sizeof(cwd)) > 0) { kputs(cwd); kputc('\n'); }
        } else if (kstrcmp(p, "cd") == 0) {
            if (syscall1(SYS_chdir, (int32_t)arg) < 0) kputs("cd: failed\n");
        } else if (kstrcmp(p, "exit") == 0) {
            break;
        } else {
            kputs("unknown: "); kputs(p); kputc('\n');
        }
    }
    syscall1(SYS_exit, 0);
}
