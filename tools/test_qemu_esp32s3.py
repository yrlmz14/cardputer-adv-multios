#!/usr/bin/env python3
"""
Build an exact 8 MB raw ESP32-S3 Flash image from build/ and boot it inside
Espressif's qemu-system-xtensa (-M esp32s3, 8MB Flash, 512KB SRAM, 0 PSRAM),
driving all 8 Multi-OS & peripheral stages over UART0.
"""

import glob
import os
import re
import select
import shutil
import subprocess
import sys
import time

PROJECT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BUILD = os.path.join(PROJECT, "build")
FLASH_IMG = os.path.join(BUILD, "cardputer-adv-multios-8mb.bin")

def _find_qemu():
    p = shutil.which("qemu-system-xtensa")
    if p:
        return p
    for cand in sorted(glob.glob(os.path.expanduser("~/.espressif/tools/qemu-xtensa/*/qemu/bin/qemu-system-xtensa")), reverse=True):
        if os.path.exists(cand):
            return cand
    return "/home/antigravity/.espressif/tools/qemu-xtensa/esp_develop_9.0.0_20240606/qemu/bin/qemu-system-xtensa"

QEMU_BIN = _find_qemu()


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
        if b"Guru Meditation" in log_buf or b"assert failed" in log_buf:
            raise RuntimeError("ESP32-S3 PANIC DETECTED IN QEMU!")
        if pattern in log_buf:
            return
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
        print("\n[TEST 1/10] Booted to Multi-OS Launcher on QEMU ESP32-S3 OK!")

        # 2. Diagnostics + Jev v2 Self-Test + NVS Pin Config Save
        log_buf.clear()
        send("6\n")
        wait_for(b"AUTO('open excel')=EXCEL", timeout=15.0)
        send("p\n")
        wait_for(b"[NVS-CFG]", timeout=10.0)
        send("5 6 3 4 1 0\n")
        wait_for(b"Saved to NVS: OK", timeout=10.0)
        wait_for(b"Select [1=DOS", timeout=15.0)
        print("\n[TEST 2/10] Diagnostics, Jev v2 Self-Test & NVS Pin Persistence OK!")

        # 3. Wi-Fi Credentials NVS Persistence (for COM1 Hayes Modem & Telnet KBD)
        log_buf.clear()
        send("6\n")
        wait_for(b"'w' for Wi-Fi NVS", timeout=10.0)
        send("w\n")
        wait_for(b"[WIFI-CFG]", timeout=10.0)
        send("CardputerNet Secret123\n")
        wait_for(b"[WIFI-CFG] Saved to NVS: OK", timeout=10.0)
        wait_for(b"Select [1=DOS", timeout=15.0)
        print("\n[TEST 3/10] Wi-Fi COM1 Hayes Modem NVS Credentials Save OK!")

        # 4. Jev v2 Interactive Auto-Domain + Custom Teachable Macro
        log_buf.clear()
        send("5\n")
        wait_for(b"Choose domain", timeout=10.0)
        send("m\n")
        wait_for(b"[JEV-MACRO]", timeout=10.0)
        send("my game=DIGGER\n")
        wait_for(b"[JEV-MACRO] Saved: OK", timeout=10.0)
        wait_for(b"Select [1=DOS", timeout=15.0)
        send("5\n")
        wait_for(b"Choose domain", timeout=10.0)
        send("a\n")
        wait_for(b"Query:", timeout=10.0)
        send("my game\n")
        wait_for(b"#1: DIGGER", timeout=10.0)
        send("\n")
        wait_for(b"Select [1=DOS", timeout=15.0)
        print("\n[TEST 4/10] Jev v2 Teachable Custom Macro ('my game' -> DIGGER 100%) OK!")

        # 5. Linux i386 HLE v2 (uname + Fn+J Jev HUD + edit + httpget + echo)
        log_buf.clear()
        send("2\n")
        wait_for(b"Linux HLE v2", timeout=20.0)
        send("uname\n")
        wait_for(b"Linux cardputer-adv 5.15.0-hle i386", timeout=15.0)
        send("\x1a")  # Trigger Fn+J in-session Jev HUD!
        wait_for(b"[JEV-HUD:Linux] Intent:", timeout=10.0)
        send("show memory\n")
        wait_for(b"Pick [Enter=#1", timeout=10.0)
        send("\n")  # Inject #1 ('mem') straight into mini_sh!
        wait_for(b"brk:", timeout=15.0)
        send("edit /tmp/t\n")
        wait_for(b"=== EDIT:", timeout=15.0)
        send("hello cardputer\n")
        send(":p\n")
        wait_for(b"hello cardputer", timeout=15.0)
        send(":q\n")
        send("httpget example.com /\n")
        wait_for(b"httpget:", timeout=15.0)
        send("echo QEMU_ESP32S3_LINUX_V2_OK\n")
        wait_for(b"QEMU_ESP32S3_LINUX_V2_OK", timeout=15.0)
        send("exit\n")
        wait_for(b"[LINUX] Returned code=0", timeout=20.0)
        wait_for(b"Select [1=DOS", timeout=15.0)
        print("\n[TEST 5/10] Linux i386 HLE v2 (uname + Fn+J HUD + edit + httpget) OK!")

        # 6. Win32 HLE: Interactive 320x240 GUI Calculator (24*3= -> exit=72!)
        log_buf.clear()
        send("3c\n")
        wait_for(b"[WIN32-GUI] CreateWindowExA('Cardputer ADV - Win32 Calc'", timeout=20.0)
        send("24*3=q")
        wait_for(b"[WIN32:CALC] Returned code=72", timeout=20.0)
        wait_for(b"Select [1=DOS", timeout=15.0)
        print("\n[TEST 6/10] Win32 Interactive Calculator (24*3=72 via WM_CHAR) OK!")

        # 7. Win32 HLE: 320x240 GDI/User32 GUI Demo
        log_buf.clear()
        send("3\n")
        wait_for(b"[WIN32-GUI] CreateWindowExA", timeout=20.0)
        wait_for(b"[WIN32-GUI] MessageBoxA", timeout=20.0)
        wait_for(b"[WIN32:GUI] Returned code=0", timeout=20.0)
        wait_for(b"Select [1=DOS", timeout=15.0)
        print("\n[TEST 7/10] Win32 HLE 320x240 GDI/User32 GUI Demo OK!")

        # 8. Win32 HLE: Windows 10 ApiSet Console PE32
        log_buf.clear()
        send("4a\n")
        wait_for(b"[WIN32:ApiSet] Returned code=200", timeout=25.0)
        wait_for(b"Select [1=DOS", timeout=15.0)
        print("\n[TEST 8/10] Win32 HLE ApiSet PE32 (test_apiset.exe=200) OK!")

        # 9. Win32 HLE: Windows 7 SRWLock/InitOnce PE32
        log_buf.clear()
        send("4b\n")
        wait_for(b"[WIN32:Win7] Returned code=77", timeout=25.0)
        wait_for(b"Select [1=DOS", timeout=15.0)
        print("\n[TEST 9/10] Win32 HLE Win7 PE32 (test_win7.exe=77) OK!")

        # 10. DOS ADV86 (microSD/SRAM swap + 8086 BIOS/CPU execution)
        log_buf.clear()
        send("1t\n")
        wait_for(b"[DOS] Finished:", timeout=30.0)
        wait_for(b"Select [1=DOS", timeout=15.0)
        print("\n[TEST 10/12] DOS ADV86 (Zero-Flash-Wear 8086 CPU) OK!")

        # 11. Bell Labs UNIX V6 (PDP-11/40 + KT11 MMU + KL11 in 144 KB arena)
        log_buf.clear()
        send("7t\n")
        wait_for(b"PDP-11/40 UNIX V6 OK", timeout=20.0)
        wait_for(b"[UNIX] Finished:", timeout=20.0)
        wait_for(b"Select [1=DOS", timeout=15.0)
        print("\n[TEST 11/12] Bell Labs UNIX V6 (PDP-11/40 + KT11 + KL11) OK!")

        # 12. Macintosh 128K (Motorola 68000 via Musashi + umac in 128 KB arena)
        log_buf.clear()
        send("8t\n")
        wait_for(b"RAM[0x400]=0x4D414331 ('MAC1')", timeout=25.0)
        wait_for(b"[MAC] Finished: 5 frames", timeout=20.0)
        wait_for(b"Select [1=DOS", timeout=15.0)
        print("\n[TEST 12/12] Macintosh 128K (Motorola 68000 + VIA + 512x342 VRAM) OK!")

        m = re.findall(rb"Free Internal SRAM: (\d+) bytes", bytes(log_buf))
        if m:
            sram = int(m[-1])
            print(f"\n[SUMMARY] ALL 12/12 QEMU ESP32-S3 TESTS PASSED! Final Free Internal SRAM = {sram} bytes ({sram/1024:.1f} KB)")
            assert sram > 75 * 1024, f"Free SRAM too low: {sram}"
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=3)
        except Exception:
            proc.kill()


if __name__ == "__main__":
    make_8mb_flash()
    run_qemu_tests()
