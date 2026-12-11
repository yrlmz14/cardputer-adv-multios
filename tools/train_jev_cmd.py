#!/usr/bin/env python3
"""
Train a tiny Jev-style "System One" single-pass command decision model
for Cardputer ADV (ESP32-S3FN8).

Architecture:
  Input:  256-dim FNV-1a hashed char-3gram + word-unigram bag-of-features
  Hidden: 64-dim ReLU (INT8 quantized weights)
  Output: 51 logits = 24 DOS commands + 24 Linux commands + 3 OS routes

Exports:
  components/jev_cmd/include/jev_weights.h  (~20 KB Flash .rodata, 0 SRAM)
"""

import argparse
import math
import os
import random
import sys

D_IN = 512
D_HID = 64

DOS_CMDS = [
    ("DIR",    "List files and directories", [
        "dir", "list files", "show files", "what files are here", "list directory",
        "show folder contents", "files in folder", "see all files", "dir /w", "ls files",
        "show me the files", "directory listing", "check files", "view files"
    ]),
    ("CD",     "Change directory", [
        "cd", "change directory", "go to folder", "enter folder", "open directory",
        "switch folder", "cd ..", "go back folder", "parent directory", "navigate folder",
        "move to directory", "change path"
    ]),
    ("CLS",    "Clear screen", [
        "cls", "clear screen", "clean screen", "wipe screen", "clear display",
        "clear terminal", "empty screen", "reset screen", "clean console", "clr"
    ]),
    ("TYPE",   "Display text file contents", [
        "type", "read file", "show file", "print file", "view text file",
        "open text file", "display file contents", "cat file", "show readme", "read txt"
    ]),
    ("COPY",   "Copy files", [
        "copy", "copy file", "duplicate file", "clone file", "backup file",
        "make a copy", "cp file", "copy to disk", "copy document"
    ]),
    ("DEL",    "Delete files", [
        "del", "delete file", "remove file", "erase file", "rm file",
        "trash file", "get rid of file", "delete old file", "erase document"
    ]),
    ("MD",     "Make directory", [
        "md", "mkdir", "make directory", "create folder", "new folder",
        "create directory", "make new folder", "add directory"
    ]),
    ("RD",     "Remove directory", [
        "rd", "rmdir", "remove directory", "delete folder", "remove empty folder",
        "erase directory", "delete directory"
    ]),
    ("MEM",    "Show memory usage", [
        "mem", "memory", "show memory", "free ram", "check ram", "how much ram",
        "memory usage", "available memory", "ram info", "conventional memory"
    ]),
    ("VER",    "Show DOS version", [
        "ver", "version", "dos version", "what os", "system version",
        "os version", "which dos", "show version"
    ]),
    ("DATE",   "Show or set date", [
        "date", "what day is it", "today date", "show date", "current date",
        "set date", "calendar date", "check date"
    ]),
    ("TIME",   "Show or set time", [
        "time", "what time is it", "current time", "show clock", "check time",
        "set time", "clock", "now time"
    ]),
    ("WIN",    "Start Windows 1.01 / 2.03", [
        "win", "start windows", "launch windows", "boot windows", "run windows",
        "open windows", "win 1.01", "win 2.03", "gui", "start desktop", "excel"
    ]),
    ("EDIT",   "Open text editor", [
        "edit", "te", "text editor", "edit file", "write file", "open editor",
        "modify file", "notepad", "nano", "create text"
    ]),
    ("CHKDSK", "Check disk health and space", [
        "chkdsk", "check disk", "disk space", "free disk", "scan drive",
        "disk errors", "storage space", "check drive"
    ]),
    ("REN",    "Rename a file", [
        "ren", "rename", "rename file", "change file name", "move file name",
        "new name for file"
    ]),
    ("TREE",   "Show directory tree", [
        "tree", "folder tree", "directory tree", "show subfolders", "map folders",
        "recursive folders"
    ]),
    ("MORE",   "Paginate long output", [
        "more", "page output", "pause output", "scroll page", "one page at a time",
        "paginate text"
    ]),
    ("PATH",   "Show or set search PATH", [
        "path", "search path", "executable path", "show path", "set path"
    ]),
    ("SET",    "Show environment variables", [
        "set", "env", "environment variables", "show env", "config vars", "set var"
    ]),
    ("FORMAT", "Format a disk", [
        "format", "format disk", "wipe drive", "format floppy", "erase disk"
    ]),
    ("FDISK",  "Manage disk partitions", [
        "fdisk", "partitions", "disk partition", "manage partitions", "partition table"
    ]),
    ("HELP",   "Show DOS command help", [
        "help", "commands", "what can i do", "list commands", "dos help",
        "manual", "usage", "show help"
    ]),
    ("EXIT",   "Exit shell / return", [
        "exit", "quit", "leave dos", "close shell", "back to menu", "shutdown"
    ]),
    ("EXCEL",  "Launch Microsoft Excel 2.0", [
        "excel", "open excel", "spreadsheet", "sheets", "run excel", "start excel",
        "budget table", "win 2.03 excel", "launch spreadsheet"
    ]),
    ("PAINT",  "Launch Windows 1.01 Paint", [
        "paint", "open paint", "draw", "drawing app", "sketch", "mspaint",
        "start paint", "paint picture", "canvas"
    ]),
    ("CALC",   "Launch Windows Calculator", [
        "calc", "calculator", "open calculator", "do math", "calculate", "arithmetic",
        "start calc", "run calculator"
    ]),
    ("NOTEPAD","Launch Windows Notepad", [
        "notepad", "open notepad", "notes", "take notes", "write note", "start notepad",
        "memo pad", "text notes"
    ]),
    ("TERMINAL","Launch Windows Terminal / BBS", [
        "terminal", "modem", "bbs", "telnet", "dial", "atdt", "serial comm",
        "open terminal", "connect wifi modem"
    ]),
    ("DIR /W", "Wide paginated directory list", [
        "dir /w", "dir /p", "wide dir", "compact file list", "paged files",
        "list files wide", "short directory"
    ]),
]

LINUX_CMDS = [
    ("ls",     "List directory contents", [
        "ls", "list files", "show files", "what files are here", "list directory",
        "dir", "show folder", "files in sd", "see all files"
    ]),
    ("cd",     "Change working directory", [
        "cd", "change directory", "go to folder", "enter folder", "open dir",
        "switch directory", "cd /sd", "go back", "parent dir"
    ]),
    ("cat",    "Print file contents", [
        "cat", "read file", "show file", "print file", "view text",
        "display file", "type file", "read text file", "open text"
    ]),
    ("pwd",    "Print current directory", [
        "pwd", "where am i", "current directory", "working directory", "current path",
        "show path", "what folder"
    ]),
    ("clear",  "Clear terminal screen", [
        "clear", "cls", "clear screen", "clean terminal", "wipe screen",
        "reset screen", "empty screen", "clean display"
    ]),
    ("cp",     "Copy files", [
        "cp", "copy", "copy file", "duplicate file", "clone file", "backup file"
    ]),
    ("mv",     "Move or rename files", [
        "mv", "move", "rename", "move file", "rename file", "change filename"
    ]),
    ("rm",     "Remove files", [
        "rm", "remove", "delete", "delete file", "remove file", "erase file", "del"
    ]),
    ("mkdir",  "Create directory", [
        "mkdir", "make directory", "create folder", "new folder", "new dir", "md"
    ]),
    ("rmdir",  "Remove empty directory", [
        "rmdir", "remove directory", "delete folder", "remove dir", "rd"
    ]),
    ("mem",    "Show guest arena memory", [
        "mem", "memory", "show memory", "arena memory", "sram usage",
        "check ram", "how much memory"
    ]),
    ("uptime", "Show system uptime", [
        "uptime", "how long running", "system uptime", "boot time", "running time",
        "clock uptime"
    ]),
    ("echo",   "Print text to terminal", [
        "echo", "print text", "say hello", "output string", "write message", "print"
    ]),
    ("ps",     "List running processes", [
        "ps", "processes", "running tasks", "show tasks", "task list", "active procs"
    ]),
    ("free",   "Show free memory", [
        "free", "free ram", "free memory", "available ram", "ram left", "free -h"
    ]),
    ("df",     "Show disk free space", [
        "df", "disk space", "sd space", "free storage", "disk usage", "df -h"
    ]),
    ("uname",  "Show kernel / system info", [
        "uname", "system info", "kernel version", "os info", "uname -a", "arch"
    ]),
    ("grep",   "Search text in files", [
        "grep", "search text", "find word", "filter lines", "search inside file"
    ]),
    ("find",   "Search for files", [
        "find", "find file", "locate file", "search files", "where is file"
    ]),
    ("head",   "Show first lines of file", [
        "head", "first lines", "top of file", "beginning of file", "show start"
    ]),
    ("tail",   "Show last lines of file", [
        "tail", "last lines", "end of file", "bottom of file", "recent logs"
    ]),
    ("chmod",  "Change file permissions", [
        "chmod", "permissions", "make executable", "change mode", "chmod +x"
    ]),
    ("hexdump","Inspect file bytes in hex", [
        "hexdump", "hex dump", "inspect binary", "view hex", "show raw bytes", "xxd"
    ]),
    ("ls -la", "Detailed list with hidden files", [
        "ls -la", "ls -l", "long listing", "hidden files", "detailed files", "all files detail"
    ]),
    ("help",   "Show shell help", [
        "help", "commands", "list commands", "usage", "manual", "what commands"
    ]),
    ("exit",   "Exit Linux shell", [
        "exit", "quit", "logout", "close shell", "back to menu", "reboot"
    ]),
]

OS_ROUTES = [
    ("dos",   "Launch DOS / Windows 1.01 & 2.03 (ADV86)", [
        "dos", "msdos", "freedos", "windows 1", "windows 2", "win 1.01", "win 2.03",
        "excel", "8086", "adv86", "cga", "dos games", "boot floppy", "floppy image",
        "dir", "chkdsk", "com program", "classic pc"
    ]),
    ("linux", "Launch Linux i386 HLE Shell", [
        "linux", "shell", "bash", "sh", "elf", "i386", "unix", "terminal",
        "mini_sh", "ls", "cat", "pwd", "uptime", "grep", "posix", "linux binary"
    ]),
    ("win32", "Launch Lightweight Win32 HLE", [
        "win32", "exe", "pe32", "windows app", "win7", "win10", "run exe",
        "windows program", "kernel32", "apiset", "win32 console", "gdi app", "calc"
    ]),
]

NUM_OUT = len(DOS_CMDS) + len(LINUX_CMDS) + len(OS_ROUTES)


def fnv1a_32(data: bytes) -> int:
    h = 2166136261
    for b in data:
        h ^= b
        h = (h * 16777619) & 0xFFFFFFFF
    return h


def extract_features(text: str):
    """Exact same feature hashing as components/jev_cmd/jev_engine.c."""
    s = text.strip().lower()
    clean = []
    prev_sp = True
    for ch in s:
        if ('a' <= ch <= 'z') or ('0' <= ch <= '9') or ch in ('/', '.', '-', '_', '+', '?'):
            clean.append(ch)
            prev_sp = False
        elif not prev_sp:
            clean.append(' ')
            prev_sp = True
    norm = ''.join(clean).strip()
    feats = [0.0] * D_IN
    if not norm:
        return feats

    # 1. Word unigrams (weight 2.0)
    for w in norm.split(' '):
        if w:
            idx = fnv1a_32(b"w:" + w.encode('ascii', 'ignore')) & (D_IN - 1)
            feats[idx] += 2.0

    # 2. Character trigrams on padded string (weight 1.0)
    padded = "^" + norm + "$"
    b = padded.encode('ascii', 'ignore')
    for i in range(len(b) - 2):
        idx = fnv1a_32(b[i:i+3]) & (D_IN - 1)
        feats[idx] += 1.0

    # L2 normalize
    norm2 = math.sqrt(sum(v * v for v in feats))
    if norm2 > 1e-8:
        inv = 1.0 / norm2
        feats = [v * inv for v in feats]
    return feats


def augment_phrase(phrase: str, rng: random.Random):
    """Create natural paraphrases and slight typos for training."""
    variants = [phrase]
    prefixes = ["please ", "can you ", "i want to ", "run ", "how to ", "show ", "do "]
    for p in prefixes:
        variants.append(p + phrase)
    suffixes = [" now", " please", " here"]
    for s in suffixes:
        variants.append(phrase + s)
    if len(phrase) >= 5:
        pos = rng.randint(1, len(phrase) - 2)
        if phrase[pos].isalpha():
            variants.append(phrase[:pos] + phrase[pos+1:])
    return variants


def build_dataset(seed=42):
    rng = random.Random(seed)
    train_data = []  # (x, target, dom_start, dom_len)
    eval_data = []

    def add_domain(items, offset):
        dom_len = len(items)
        for local_idx, (cmd, desc, phrases) in enumerate(items):
            y = offset + local_idx
            # Also include description words in training
            desc_l = desc.lower()
            shuffled = list(phrases)
            rng.shuffle(shuffled)
            split = max(1, len(shuffled) - 2)
            tr_phrases = shuffled[:split] + [desc_l]
            ev_phrases = shuffled[split:]
            for p in tr_phrases:
                for v in augment_phrase(p, rng):
                    train_data.append((extract_features(v), y, offset, dom_len, v))
            train_data.append((extract_features(cmd.lower()), y, offset, dom_len, cmd.lower()))
            for p in ev_phrases:
                eval_data.append((extract_features(p), y, offset, dom_len, p))

    add_domain(DOS_CMDS, 0)
    add_domain(LINUX_CMDS, len(DOS_CMDS))
    add_domain(OS_ROUTES, len(DOS_CMDS) + len(LINUX_CMDS))
    return train_data, eval_data


def train_model(epochs=35, lr=0.14, seed=42):
    rng = random.Random(seed)
    train_data, eval_data = build_dataset(seed)

    s1 = math.sqrt(2.0 / D_IN)
    s2 = math.sqrt(2.0 / D_HID)
    W1 = [[rng.gauss(0, s1) for _ in range(D_IN)] for _ in range(D_HID)]
    b1 = [0.0] * D_HID
    W2 = [[rng.gauss(0, s2) for _ in range(D_HID)] for _ in range(NUM_OUT)]
    b2 = [0.0] * NUM_OUT

    sparse_train = [
        ([(i, v) for i, v in enumerate(x) if v != 0.0], y, ds, dl)
        for (x, y, ds, dl, _) in train_data
    ]

    wd = 1.5e-3
    for ep in range(epochs):
        rng.shuffle(sparse_train)
        cur_lr = lr * (0.5 * (1.0 + math.cos(math.pi * ep / epochs)))
        total_loss = 0.0
        for nz, y, ds, dl in sparse_train:
            h = [0.0] * D_HID
            for j in range(D_HID):
                acc = b1[j]
                row = W1[j]
                for i, v in nz:
                    acc += row[i] * v
                h[j] = acc if acc > 0.0 else 0.0

            logits = [0.0] * dl
            m = -1e9
            for k in range(dl):
                o = ds + k
                acc = b2[o]
                row = W2[o]
                for j in range(D_HID):
                    hj = h[j]
                    if hj > 0.0:
                        acc += row[j] * hj
                logits[k] = acc
                if acc > m:
                    m = acc

            exps = [math.exp(l - m) for l in logits]
            se = sum(exps)
            probs = [e / se for e in exps]
            local_y = y - ds
            total_loss -= math.log(max(probs[local_y], 1e-9))

            dh = [0.0] * D_HID
            for k in range(dl):
                g = probs[k] - (1.0 if k == local_y else 0.0)
                o = ds + k
                row = W2[o]
                b2[o] -= cur_lr * g
                for j in range(D_HID):
                    hj = h[j]
                    if hj > 0.0:
                        dh[j] += g * row[j]
                        row[j] -= cur_lr * (g * hj + wd * row[j])

            for j in range(D_HID):
                if h[j] > 0.0:
                    gj = dh[j]
                    b1[j] -= cur_lr * gj
                    row = W1[j]
                    for i, v in nz:
                        row[i] -= cur_lr * (gj * v + wd * row[i])

        if (ep + 1) % 10 == 0 or ep == epochs - 1:
            print(f"[jev_train] epoch {ep+1:2d}/{epochs} loss={total_loss/len(sparse_train):.4f}")

    return W1, b1, W2, b2, eval_data


def quantize_matrix(M):
    max_abs = max(abs(v) for row in M for v in row)
    scale = max_abs / 127.0 if max_abs > 1e-8 else 1.0
    inv = 1.0 / scale
    Q = [[max(-127, min(127, int(round(v * inv)))) for v in row] for row in M]
    return Q, scale


def eval_quantized(Q1, s1, b1, Q2, s2, b2, eval_data):
    top1 = 0
    top3 = 0
    by_dom = {0: [0, 0, 0], len(DOS_CMDS): [0, 0, 0], len(DOS_CMDS)+len(LINUX_CMDS): [0, 0, 0]}
    for x, y, ds, dl, _phrase in eval_data:
        # Quantize input features to Q7 (0..127)
        xq = [min(127, int(round(v * 127.0))) for v in x]
        # Hidden layer in float-scaled INT8 (matches C engine)
        h = [0.0] * D_HID
        for j in range(D_HID):
            acc = 0
            row = Q1[j]
            for i, xv in enumerate(xq):
                if xv:
                    acc += row[i] * xv
            val = acc * (s1 / 127.0) + b1[j]
            h[j] = val if val > 0.0 else 0.0
        # Output logits
        scores = []
        for k in range(dl):
            o = ds + k
            acc = b2[o]
            row = Q2[o]
            for j in range(D_HID):
                if h[j] > 0.0:
                    acc += (row[j] * s2) * h[j]
            scores.append((acc, ds + k))
        scores.sort(reverse=True)
        by_dom[ds][2] += 1
        if scores[0][1] == y:
            top1 += 1
            by_dom[ds][0] += 1
        if any(idx == y for _, idx in scores[:3]):
            top3 += 1
            by_dom[ds][1] += 1

    n = len(eval_data)
    print(f"[jev_eval] Held-out INT8 accuracy: Top-1 = {top1}/{n} ({100.0*top1/n:.1f}%), Top-3 = {top3}/{n} ({100.0*top3/n:.1f}%)")
    names = {0: "DOS", len(DOS_CMDS): "Linux", len(DOS_CMDS)+len(LINUX_CMDS): "OS-Route"}
    for ds, (t1, t3, cnt) in by_dom.items():
        print(f"  - {names[ds]:8s}: Top-1 = {t1}/{cnt} ({100.0*t1/cnt:.1f}%), Top-3 = {t3}/{cnt} ({100.0*t3/cnt:.1f}%)")
    return top1 / n, top3 / n


def export_header(out_path, Q1, s1, b1, Q2, s2, b2):
    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    with open(out_path, "w") as f:
        f.write("/* Auto-generated by tools/train_jev_cmd.py — DO NOT EDIT */\n")
        f.write("#ifndef JEV_WEIGHTS_H\n#define JEV_WEIGHTS_H\n\n")
        f.write("#include <stdint.h>\n\n")
        f.write(f"#define JEV_D_IN    {D_IN}\n")
        f.write(f"#define JEV_D_HID   {D_HID}\n")
        f.write(f"#define JEV_NUM_DOS {len(DOS_CMDS)}\n")
        f.write(f"#define JEV_NUM_LNX {len(LINUX_CMDS)}\n")
        f.write(f"#define JEV_NUM_OS  {len(OS_ROUTES)}\n")
        f.write(f"#define JEV_NUM_OUT {NUM_OUT}\n\n")
        f.write(f"static const float JEV_W1_SCALE = {s1:.8f}f;\n")
        f.write(f"static const float JEV_W2_SCALE = {s2:.8f}f;\n\n")

        f.write("typedef struct { const char *cmd; const char *desc; } jev_label_t;\n\n")
        f.write("static const jev_label_t JEV_LABELS[JEV_NUM_OUT] = {\n")
        for cmd, desc, _ in DOS_CMDS + LINUX_CMDS + OS_ROUTES:
            f.write(f'    {{ "{cmd}", "{desc}" }},\n')
        f.write("};\n\n")

        f.write("static const int8_t JEV_W1[JEV_D_HID][JEV_D_IN] = {\n")
        for row in Q1:
            f.write("    {" + ",".join(str(v) for v in row) + "},\n")
        f.write("};\n\n")

        f.write("static const float JEV_B1[JEV_D_HID] = {\n    ")
        f.write(",".join(f"{v:.5f}f" for v in b1))
        f.write("\n};\n\n")

        f.write("static const int8_t JEV_W2[JEV_NUM_OUT][JEV_D_HID] = {\n")
        for row in Q2:
            f.write("    {" + ",".join(str(v) for v in row) + "},\n")
        f.write("};\n\n")

        f.write("static const float JEV_B2[JEV_NUM_OUT] = {\n    ")
        f.write(",".join(f"{v:.5f}f" for v in b2))
        f.write("\n};\n\n")
        f.write("#endif /* JEV_WEIGHTS_H */\n")

    weight_bytes = D_HID * D_IN + NUM_OUT * D_HID + (D_HID + NUM_OUT) * 4
    print(f"[jev_export] Wrote {out_path} ({weight_bytes} bytes in Flash .rodata, 0 B static SRAM)")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default="components/jev_cmd/include/jev_weights.h")
    ap.add_argument("--eval", action="store_true")
    args = ap.parse_args()

    W1, b1, W2, b2, eval_data = train_model()
    Q1, s1 = quantize_matrix(W1)
    Q2, s2 = quantize_matrix(W2)
    t1, t3 = eval_quantized(Q1, s1, b1, Q2, s2, b2, eval_data)
    if not args.eval:
        export_header(args.out, Q1, s1, b1, Q2, s2, b2)
    if t1 < 0.80 or t3 < 0.92:
        print("[jev_eval] WARNING: accuracy below target!", file=sys.stderr)
        sys.exit(1)


if __name__ == "__main__":
    main()
