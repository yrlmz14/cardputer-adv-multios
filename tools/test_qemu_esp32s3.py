#!/usr/bin/env python3
"""
Build an exact 8 MB raw ESP32-S3 Flash image from build/ and boot it inside
Espressif's qemu-system-xtensa (-M esp32s3, 8MB Flash, 512KB SRAM, 0 PSRAM),
driving all 8 Multi-OS & peripheral stages over UART0.
"""

import os
import re
import select
import subprocess
import sys
import time

PROJECT = "/home/antigravity/cardputer-adv-multios"
BUILD = os.path.join(PROJECT, "build")
FLASH_IMG = os.path.join(BUILD, "cardputer-adv-multios-8mb.bin")
QEMU_BIN = "/home/antigravity/.espressif/tools/qemu-xtensa/esp_develop_9.0.0_20240606/qemu/bin/qemu-system-xtensa"


def make_8mb_flash():
    img = bytearray(b"\xFF" * (8 * 1024 * 1024))
    parts = [
        (0x00000, os.path.join(BUILD, "bootloader", "bootloader.bin")),
        (0x08000, os.path.join(BUILD, "partition_table", "partition-table.bin")),
        (0x0e000, os.path.join(BUILD, "ota_data_initial.bin")),
        (0x10000, os.path.join(BUILD, "cardputer_adv_multios.bin")),
    ]
    for off, path in parts:
        if not os.path.exists(path):
            if "ota_data_initial" in path:
                continue
            raise FileNotFoundError(f"Missing build artifact: {path}")
        with open(path, "rb") as f:
            data = f.read()
        img[off:off + len(data)] = data
        print(f"[flash] Placed {os.path.basename(path):30s} ({len(data):7d} B) @ 0x{off:06x}")
    with open(FLASH_IMG, "wb") as f:
        f.write(img)
    print(f"[flash] Wrote exact 8 MB flash image: {FLASH_IMG}")


def run_qemu_tests():
    cmd = [
        QEMU_BIN,
        "-nographic",
        "-machine", "esp32s3",
        "-drive", f"file={FLASH_IMG},if=mtd,format=raw",
        "-serial", "mon:stdio",
    ]
    print(f"[qemu] Launching: {' '.join(cmd)}")
    proc = subprocess.Popen(
        cmd,
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        bufsize=0,
    )

    log_buf = bytearray()

    def wait_for(pattern: bytes, timeout: float = 25.0):
        t0 = time.time()
        while time.time() - t0 < timeout:
            if proc.poll() is not None:
                raise RuntimeError(f"QEMU exited prematurely with code {proc.returncode}")
            r, _, _ = select.select([proc.stdout], [], [], 0.2)
            if r:
                chunk = os.read(proc.stdout.fileno(), 4096)
                if chunk:
                    log_buf.extend(chunk)
                    sys.stdout.buffer.write(chunk)
                    sys.stdout.buffer.flush()
                    if b"Guru Meditation" in log_buf or b"assert failed" in log_buf:
                        raise RuntimeError("ESP32-S3 PANIC DETECTED IN QEMU!")
                    if pattern in log_buf:
                        return
        raise TimeoutError(f"Timed out waiting for {pattern!r}")

    def send(s: str):
        proc.stdin.write(s.encode("latin1"))
        proc.stdin.flush()

    try:
        # 1. Boot to Multi-OS Launcher
        wait_for(b"Select [1=DOS", timeout=30.0)
        print("\n[TEST 1/8] Booted to Multi-OS Launcher on QEMU ESP32-S3 OK!")

        # 2. Diagnostics + Jev Self-Test + NVS Pin Config Save
        log_buf.clear()
        send("6\n")
        wait_for(b"[DIAG] Jev Self-Test", timeout=15.0)
        send("p\n")
        wait_for(b"[NVS-CFG]", timeout=10.0)
        send("5 6 3 4 1 0\n")
        wait_for(b"Saved to NVS: OK", timeout=10.0)
        wait_for(b"Select [1=DOS", timeout=15.0)
        print("\n[TEST 2/8] Diagnostics, Jev Self-Test & NVS Pin Persistence OK!")

        # 3. Jev Interactive Command Chooser
        log_buf.clear()
        send("5\n")
        wait_for(b"Choose domain", timeout=10.0)
        send("l\n")
        wait_for(b"Query:", timeout=10.0)
        send("list files\n")
        wait_for(b"#1:", timeout=10.0)
        send("\n")
        wait_for(b"Select [1=DOS", timeout=15.0)
        print("\n[TEST 3/8] Jev Interactive Command Chooser OK!")

        # 4. Linux i386 HLE + In-Session Jev Fn+J (0x1A) HUD Injection!
        log_buf.clear()
        send("2\n")
        wait_for(b"mini_sh", timeout=20.0)
        send("\x1a")  # Trigger Fn+J in-session Jev HUD!
        wait_for(b"[JEV-HUD:Linux] Intent:", timeout=10.0)
        send("show memory\n")
        wait_for(b"Pick [Enter=#1", timeout=10.0)
        send("\n")  # Inject #1 ('mem') straight into mini_sh!
        wait_for(b"brk:", timeout=15.0)
        send("echo QEMU_ESP32S3_LINUX_OK\n")
        wait_for(b"QEMU_ESP32S3_LINUX_OK", timeout=15.0)
        send("exit\n")
        wait_for(b"[LINUX] Returned code=0", timeout=20.0)
        wait_for(b"Select [1=DOS", timeout=15.0)
        print("\n[TEST 4/8] Linux i386 HLE + In-Session Jev Fn+J HUD Injection OK!")

        # 5. Win32 HLE: 320x240 GDI/User32 GUI Demo (.exe compiled with MinGW i686)
        log_buf.clear()
        send("3\n")
        wait_for(b"[WIN32-GUI] CreateWindowExA", timeout=20.0)
        wait_for(b"[WIN32-GUI] MessageBoxA", timeout=20.0)
        wait_for(b"[WIN32:GUI] Returned code=0", timeout=20.0)
        wait_for(b"Select [1=DOS", timeout=15.0)
        print("\n[TEST 5/8] Win32 HLE 320x240 GDI/User32 GUI Demo (win32_gui_demo.exe) OK!")

        # 6. Win32 HLE: Windows 10 ApiSet Console PE32
        log_buf.clear()
        send("4a\n")
        wait_for(b"[WIN32:ApiSet] Returned code=200", timeout=25.0)
        wait_for(b"Select [1=DOS", timeout=15.0)
        print("\n[TEST 6/8] Win32 HLE ApiSet PE32 (test_apiset.exe=200) OK!")

        # 7. Win32 HLE: Windows 7 SRWLock/InitOnce PE32
        log_buf.clear()
        send("4b\n")
        wait_for(b"[WIN32:Win7] Returned code=77", timeout=25.0)
        wait_for(b"Select [1=DOS", timeout=15.0)
        print("\n[TEST 7/8] Win32 HLE Win7 PE32 (test_win7.exe=77) OK!")

        # 8. DOS ADV86 (512 KB Flash swap + 8086 BIOS/CPU execution)
        log_buf.clear()
        send("1t\n")
        wait_for(b"[DOS] Finished:", timeout=30.0)
        wait_for(b"Select [1=DOS", timeout=15.0)
        print("\n[TEST 8/8] DOS ADV86 (512 KB Flash swap + 8086 CPU) OK!")

        m = re.findall(rb"Free Internal SRAM: (\d+) bytes", bytes(log_buf))
        if m:
            sram = int(m[-1])
            print(f"\n[SUMMARY] ALL 8/8 QEMU ESP32-S3 TESTS PASSED! Final Free Internal SRAM = {sram} bytes ({sram/1024:.1f} KB)")
            assert sram > 95 * 1024, f"Free SRAM too low: {sram}"
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=3)
        except Exception:
            proc.kill()


if __name__ == "__main__":
    make_8mb_flash()
    run_qemu_tests()
