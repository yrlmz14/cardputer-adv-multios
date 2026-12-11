# Cardputer ADV Multi-OS Firmware

Unified **ESP-IDF v5.3.2** multi-OS firmware for the **M5Stack Cardputer ADV** (`ESP32-S3FN8`, 8 MB Flash, 512 KB internal SRAM, **0 PSRAM**) modded with a **Waveshare 2.4" Non-Touch SPI LCD (`ILI9341`, 320×240)** on the 14-pin EXT header.

## Screenshots

| Multi-OS Boot Launcher (320×240) | Built-in 1.14" ST7789V2 HUD (240×135) |
| :---: | :---: |
| ![Multi-OS Boot Launcher](docs/screenshots/launcher.png) | ![Built-in 1.14 inch ST7789V2 HUD](docs/screenshots/hud_st7789.png) |

| Windows 1.01 MS-DOS Executive (Antialiased CGA6) | Windows 2.03 + Excel 2.0 (Antialiased CGA6) |
| :---: | :---: |
| ![Windows 1.01 MS-DOS Executive](docs/screenshots/windows_1_01.png) | ![Windows 2.03 MS-DOS Executive](docs/screenshots/windows_2_03.png) |

| Win32 HLE Interactive Calculator (`24*3=72`) | Win32 HLE 320×240 GDI/User32 GUI Demo |
| :---: | :---: |
| ![Win32 HLE Interactive Calculator](docs/screenshots/win32_calc.png) | ![Win32 HLE GDI Demo](docs/screenshots/win32_gui.png) |

| Linux i386 HLE v2 (`mini_sh.elf` 53×30) | Jev System-1 v2 Command AI (INT8 `<0.5 ms`) |
| :---: | :---: |
| ![Linux i386 HLE Shell](docs/screenshots/linux_hle.png) | ![Jev System-1 Command AI](docs/screenshots/jev_ai.png) |

| Bell Labs UNIX V6 (`PDP-11/40` RK05) | Classic Macintosh 128K (`68000` 512×342) |
| :---: | :---: |
| ![Bell Labs UNIX V6](docs/screenshots/unix_v6.png) | ![Classic Macintosh 128K](docs/screenshots/mac_128k.png) |

---

## Features (`v1.3.0`)
1. **DOS / Windows 1.01 & 2.03 (`ADV86`)**:
   - Full 8086 Fake86 core with **512 KB guest RAM** backed by a **microSD swap file (`/sd/.dos_swap.bin`) — zero internal ESP32-S3 Flash wear** (automatically falls back to 128 KB pure-SRAM when no SD card is inserted), with low-memory pages `0..3` pinned in SRAM.
   - **10-Slot Instant Save & Load States (`Fn+5` / `Fn+9`, Slots `0–9`)**: Pick any slot on the 1.14" HUD to dump/restore full 512 KB guest RAM + 8086 CPU + 16 KB CGA VRAM + PIT/PIC to `/sd/dos/state_N.sav` — keep separate 1-second resume states for Windows 1.01, Windows 2.03 + Excel, and DOS games!
   - 3-level horizontally antialiased 640×200 → 320×200 CGA Mode 6 (crisp Windows 1.01 & 2.03 text) and 1:1 320×200 / 80×25 text.
   - **Keyboard Mouse (`Fn+M`) + Visible Cursor Overlay**, **BMI270 IMU tilt-mouse**, **ES8311 + I2S0 PC speaker with live Volume (`Fn+[` / `Fn+]`, NVS-saved, click-free ramp)**, **Turbo/1x toggle (`Fn+T`)**, **Live Hot-Swap Floppy (`Fn+D`)**, and **Wi-Fi COM1 Hayes Modem (`0x3F8`, `ATDT host:port`)** for Windows 1.01 `TERMINAL.EXE`.
2. **Linux i386 HLE v2 (`cardputer-i386-hle`)**:
   - Static `EM_386` ELF loader with Flash XIP (`mini_sh.elf` v2 with `ls`, `cat`, `cp`, `rm`, `mkdir`, `write`, `hexdump`, `edit <file>` text editor, `httpget <host> [path]` Wi-Fi HTTP client via `SYS_httpget=399`, `uname`, `free`, `mem`, `uptime`, `cd`, `pwd`) + `/sd/linux/*.elf` on a **53×30** terminal.
3. **Lightweight Win32 HLE (`Windows-win32-HLE`)**:
   - 0-PSRAM **24-segment virtual-to-arena MMU** (`144 KB` shared arena), ApiSet redirection, SRWLock/InitOnce/WaitOnAddress, **320×240 GDI/User32 GUI thunks** (`CreateWindowExA`, `MessageBoxA`, `GetMessageA` `WM_CHAR`, `Rectangle`, `Ellipse`, `FillRect`, `TextOutA`, `SetPixel`).
   - Embedded `win32_calc.exe` (`3c`), `win32_gui_demo.exe` (`3`), `test_apiset.exe`, `test_win7.exe`, plus `/sd/win32/*.exe`.
4. **Bell Labs UNIX V6 (`[7]`, PDP-11/40 + KT11 MMU + RK05)**:
   - Full PDP-11/40 + KT11 MMU + KW11 60 Hz clock + KL11 console + RK05 disk controller running purely in the **144 KB shared SRAM arena** (zero swap, zero extra static SRAM).
   - Drop `unix_v6.rk` into `/sd/unix/` and type `rkunix` at `@` → `login: root` to boot authentic 1975 Bell Labs UNIX V6!
5. **Classic Macintosh 128K (`[8]`, Motorola 68000 via `umac` + Musashi)**:
   - Full Motorola 68000 + VIA + SCC + PV Sony floppy driver running in **128 KB of the shared SRAM arena** with a crisp **512×342 → 320×240** 4-level antialiased grayscale blitter, BMI270 tilt-mouse + `Fn+M` keyboard mouse!
   - Drop your 128 KB Mac Plus v3 ROM as `/sd/mac/vMac.ROM` + 400K/800K `.dsk` floppies into `/sd/mac/` (ROM is automatically patched and cached XIP in Flash once for **0 B SRAM** usage!). Includes an embedded open-source 68000 self-test ROM when no SD ROM is present.
6. **Tiny Jev System-1 v2 Command Chooser (`jev_cmd`) + User-Teachable Macros**:
   - Trained INT8 single-pass MLP (`37 KB` in Flash `.rodata`, **0 B static SRAM**, `< 0.5 ms` on ESP32-S3, **89.0% held-out Top-3**) with **Auto-Domain**, Windows 1/2 app intents (`EXCEL`, `PAINT`, `CALC`, `NOTEPAD`, `TERMINAL`), and `[m] Teach` custom macros (`/sd/jev_custom.txt`).
   - Accessible from the Launcher **and mid-session via `Fn+J`** on the built-in 1.14" HUD.
7. **Universal Zero-FB Screenshots (`Fn+S`) + PWM Brightness (`Fn+-` / `Fn+=`) & Auto-Dim + Wi-Fi Telnet Keyboard Bridge**:
   - 5 kHz LEDC PWM dimming on both screens (NVS-saved) + 60s idle auto-dim to 15%.
   - Enable `'t'` in `[6] Diagnostics` to type into any OS from a laptop/phone (`telnet <cardputer-ip> 23`).
8. **GitHub Actions CI/CD + Verified 12/12 on Real QEMU ESP32-S3**:
   - `.github/workflows/build.yml` builds on `espressif/idf:v5.3.2`, runs all **12/12** QEMU ESP32-S3 tests (Launcher, Diag/NVS, Wi-Fi, Jev Macro, Linux v2 + `edit`/`httpget`, Win32 Calc, Win32 GUI, ApiSet, Win7, DOS 8086, **UNIX V6 PDP-11/40**, **Mac 128K 68000**), and auto-publishes release binaries on `v*` tags.

## Hotkeys
| Shortcut | Action |
| :--- | :--- |
| `Fn+J` | Open Jev System-1 v2 Assistant on the 1.14" HUD & inject command |
| `Fn+5` / `Fn+9` | Multi-Slot (`0–9`) Instant Save / Load DOS & Windows 1.01/2.03 state |
| `Fn+-` / `Fn+=` | Decrease / Increase PWM Backlight Brightness (NVS-saved + 60s auto-dim) |
| `Fn+[` / `Fn+]` | Decrease / Increase ES8311 Speaker Volume (0–100%, saved to NVS) |
| `Fn+M` | Toggle Keyboard Mouse Mode in DOS/Windows (arrows/WASD + Enter/Backspace) |
| `Fn+T` | Toggle DOS Turbo / 1x speed |
| `Fn+D` | Hot-swap DOS floppy image (`A:`) on the 1.14" HUD |
| `Fn+S` | Save 320×240 24-bit `.bmp` screenshot to `/sd/screenshots/` |
| `Fn+Esc` | Return to Multi-OS Launcher |

## Waveshare 2.4" LCD Pinout (EXT Header)
Default wiring on Cardputer ADV 14-pin EXT header (`SPI3` shared with microSD):
- `SCK` = `GPIO 40` (EXT Pin 7)
- `MOSI` = `GPIO 14` (EXT Pin 9)
- `CS` = `GPIO 5` (EXT Pin 13)
- `DC` = `GPIO 6` (EXT Pin 5)
- `RST` = `GPIO 3` (EXT Pin 1)
- `BL` = `GPIO 4` (or tied to 3.3V)

Override pins either on-device via **`[6] Diagnostics & NVS`** (`p`) or via `/sd/display.cfg`:
```ini
cs = 5
dc = 6
rst = 3
bl = 4
rotation = 1
spi_mhz = 40
invert = 0
ext = 1
```

## Flashing
Download prebuilt binaries from the [Releases](https://github.com/yrlmz14/cardputer-adv-multios/releases) page:
- **M5Launcher (Recommended)**: Copy `cardputer-adv-multios-launcher.bin` to your FAT32 microSD card and install via M5Launcher.
- **Standalone 8 MB Flash**:
  ```bash
  gunzip cardputer-adv-multios-8mb.bin.gz
  python -m esptool --chip esp32s3 -b 460800 write_flash 0x0 cardputer-adv-multios-8mb.bin
  ```

## Reproducing QEMU ESP32-S3 Verification
```bash
source $IDF_PATH/export.sh
idf.py set-target esp32s3 && idf.py build
python3 tools/test_qemu_esp32s3.py
```
