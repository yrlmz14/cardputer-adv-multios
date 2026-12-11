#!/usr/bin/env python3
"""
Prepare a ready-to-copy microSD card directory (sd_card_ready/) for Cardputer ADV Multi-OS.
- Copies win1.img (Windows 1.01) & games.img from ADV86
- Copies cardputer86.img (Windows 2.03 + Excel 2.0) AND automatically fixes its AUTOEXEC.BAT
  by commenting out the undecompressed SZDD MOUSE.COM (since rt_dos has built-in INT 33h mouse)
- Copies mini_sh.elf to /sd/linux/
- Copies win32_gui_demo.exe and win32_calc.exe (if built) to /sd/win32/
- Generates sample /sd/display.cfg and /sd/wifi.cfg templates
"""
import os
import shutil

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ADV86_DATA = "/home/antigravity/yrlmz14/ADV86/ESP32/CardPuter86/data"
OUT = os.path.join(ROOT, "sd_card_ready")

def main():
    for sub in ["dos", "linux", "win32", "screenshots"]:
        os.makedirs(os.path.join(OUT, sub), exist_ok=True)

    # 1. DOS / Windows 1.01 & 2.03 floppy images
    if os.path.isdir(ADV86_DATA):
        for img in ["win1.img", "games.img"]:
            src = os.path.join(ADV86_DATA, img)
            if os.path.exists(src):
                shutil.copy2(src, os.path.join(OUT, "dos", img))
                print(f"[SD] Copied {img}")

        # Fix cardputer86.img AUTOEXEC.BAT (SZDD MOUSE.COM -> REM MOUSE.COM)
        src_w203 = os.path.join(ADV86_DATA, "cardputer86.img")
        if os.path.exists(src_w203):
            data = bytearray(open(src_w203, "rb").read())
            old_bat = b"@ECHO OFF\r\nMOUSE.COM\r\nWIN.COM\r\n"
            new_bat = b"@ECHO OFF\r\nREM MOUSE.COM\r\nWIN\r\n"
            idx = data.find(old_bat)
            if idx != -1:
                data[idx:idx + len(old_bat)] = new_bat
                print(f"[SD] Patched cardputer86.img AUTOEXEC.BAT at offset 0x{idx:x} (removed broken SZDD MOUSE.COM)")
            open(os.path.join(OUT, "dos", "cardputer86.img"), "wb").write(data)
            print("[SD] Wrote fixed dos/cardputer86.img (Windows 2.03 + Excel 2.0)")

    # 2. Linux i386 HLE binaries
    mini_sh = os.path.join(ROOT, "components", "rt_linux", "mini_sh.elf")
    if os.path.exists(mini_sh):
        shutil.copy2(mini_sh, os.path.join(OUT, "linux", "mini_sh.elf"))
        print("[SD] Copied linux/mini_sh.elf")

    # 3. Win32 HLE binaries
    for exe in [
        os.path.join(ROOT, "components", "rt_win32", "win32_gui_demo.exe"),
        os.path.join(ROOT, "components", "rt_win32", "win32_calc.exe"),
        os.path.join(ROOT, "components", "rt_win32", "test_apiset.exe"),
        os.path.join(ROOT, "components", "rt_win32", "test_win7.exe"),
    ]:
        if os.path.exists(exe):
            shutil.copy2(exe, os.path.join(OUT, "win32", os.path.basename(exe)))
            print(f"[SD] Copied win32/{os.path.basename(exe)}")

    # 4. Config templates
    open(os.path.join(OUT, "display.cfg.example"), "w").write(
        "# Optional Waveshare 2.4\" ILI9341 pin override (rename to display.cfg)\n"
        "cs=5\ndc=6\nrst=3\nbl=4\nrotation=1\ninvert=0\n"
    )
    open(os.path.join(OUT, "wifi.cfg.example"), "w").write(
        "# Optional Wi-Fi credentials for COM1 Hayes Modem (rename to wifi.cfg)\n"
        "ssid=YourWiFiSSID\npass=YourWiFiPassword\n"
    )
    print(f"[SD] Done! Copy the contents of {OUT}/ to your microSD card root.")

if __name__ == "__main__":
    main()
