# Cardputer ADV Multi-OS Firmware

Unified **ESP-IDF v5.3.2** multi-OS firmware for the **M5Stack Cardputer ADV** (`ESP32-S3FN8`, 8 MB Flash, 512 KB internal SRAM, **0 PSRAM**) modded with a **Waveshare 2.4" Non-Touch SPI LCD (`ILI9341`, 320×240)** on the 14-pin EXT header.

## Features
1. **DOS / Windows 1.01 & 2.03 (`ADV86`)**: Full 8086 Fake86 core with 512 KB guest RAM (128 KB LRU page cache in shared arena + 576 KB Flash `swap` partition via `wear_levelling`), 1:1 320×200 CGA/80×25 text scanline output, **ES8311 + I2S0 PC speaker audio**, and **BMI270 IMU tilt-mouse** steering.
2. **Linux i386 HLE (`cardputer-i386-hle`)**: Static `EM_386` ELF loader with Flash XIP (`mini_sh.elf` embedded + `/sd/linux/*.elf`), **53×30** terminal on 320×240 display.
3. **Lightweight Win32 HLE (`Windows-win32-HLE`)**: Adapted for 0-PSRAM ESP32-S3 with a **24-segment virtual-to-arena MMU**, ApiSet redirection, SRWLock/InitOnce/WaitOnAddress, **320×240 GDI/User32 GUI thunks** (`CreateWindowExA`, `MessageBoxA`, `FillRect`, `TextOutA`, `SetPixel`), embedded `win32_gui_demo.exe` + `test_apiset.exe` + `test_win7.exe`, plus `/sd/win32/*.exe`.
4. **Tiny Jev System-1 Command Chooser (`jev_cmd`)**: Trained INT8 single-pass decision model (`36.5 KB` in Flash `.rodata`, <1 ms inference on ESP32-S3) accessible from the Launcher **and mid-session via `Fn+J`** on the built-in 1.14" HUD without disturbing the 2.4" main screen.
5. **Interactive SD Card File Browser**: Browse `/sd/dos/*.img`, `/sd/linux/*.elf`, and `/sd/win32/*.exe` straight from the Launcher.
6. **Dual-Screen HAL + Battery % + NVS Pin Configurator**: Primary Waveshare 2.4" ILI9341 (`320×240`) sharing `SPI3` safely with microSD (`CS=12`), plus built-in 1.14" ST7789V2 (`240×135`) on `SPI2` as live HUD with Battery %. Edit and save `CS/DC/RST/BL/rotation/invert` right from `[6] Diagnostics & NVS Pins` or `/sd/display.cfg`.
7. **Verified on Real QEMU ESP32-S3**: All 8 stages pass on `qemu-system-xtensa -M esp32s3` (`8 MB` Flash, `512 KB` SRAM, `0` PSRAM) with `110.5 KB` free internal SRAM remaining.

## Waveshare 2.4" LCD Pinout (EXT Header)
Default wiring on Cardputer ADV 14-pin EXT header (`SPI3` shared with microSD):
- `SCK` = `GPIO 40` (EXT Pin 7)
- `MOSI` = `GPIO 14` (EXT Pin 9)
- `CS` = `GPIO 5` (EXT Pin 13)
- `DC` = `GPIO 6` (EXT Pin 5)
- `RST` = `GPIO 3` (EXT Pin 1)
- `BL` = `GPIO 4` (or tied to 3.3V)

Override pins either on-device via **`[6] Diagnostics & NVS Pins`** (`p`) or via `/sd/display.cfg`:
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
  python -m esptool --chip esp32s3 -b 460800 write_flash 0x0 cardputer-adv-multios-8mb.bin
  ```

## Reproducing QEMU ESP32-S3 Verification
```bash
source $IDF_PATH/export.sh
idf.py set-target esp32s3 && idf.py build
python3 tools/test_qemu_esp32s3.py
```
