/*
 * Universal Zero-FB 320x240 24-bit BMP Screenshot Capture (Fn+S)
 * Uses 0 bytes of static SRAM — streams one scanline at a time directly to SD.
 */
#include "hal_adv.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static void put_le16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
}

static void put_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
    p[2] = (uint8_t)((v >> 16) & 0xFF);
    p[3] = (uint8_t)((v >> 24) & 0xFF);
}

bool hal_screenshot_capture_bmp(const char *path, hal_scanline_cb_t row_cb, void *ctx)
{
    if (!path || !path[0] || !row_cb) return false;

    FILE *fp = fopen(path, "wb");
    if (!fp) return false;

    const uint32_t w = ADV_LCD_W;
    const uint32_t h = ADV_LCD_H;
    const uint32_t row_bytes = w * 3; /* 960 bytes, multiple of 4 */
    const uint32_t img_bytes = row_bytes * h;
    const uint32_t file_bytes = 54 + img_bytes;

    uint8_t hdr[54];
    memset(hdr, 0, sizeof(hdr));
    hdr[0] = 'B';
    hdr[1] = 'M';
    put_le32(hdr + 2, file_bytes);
    put_le32(hdr + 10, 54);
    put_le32(hdr + 14, 40);
    put_le32(hdr + 18, w);
    put_le32(hdr + 22, h); /* bottom-up standard Windows BMP */
    put_le16(hdr + 26, 1);
    put_le16(hdr + 28, 24);
    put_le32(hdr + 34, img_bytes);

    if (fwrite(hdr, 1, sizeof(hdr), fp) != sizeof(hdr)) {
        fclose(fp);
        return false;
    }

    uint16_t rgb565[ADV_LCD_W];
    uint8_t bgr[ADV_LCD_W * 3];

    for (int y = (int)h - 1; y >= 0; y--) {
        memset(rgb565, 0, sizeof(rgb565));
        row_cb((uint16_t)y, rgb565, ctx);
        for (int x = 0; x < (int)w; x++) {
            uint16_t c = rgb565[x];
            uint8_t r = (uint8_t)(((c >> 11) & 0x1F) * 255 / 31);
            uint8_t g = (uint8_t)(((c >> 5) & 0x3F) * 255 / 63);
            uint8_t b = (uint8_t)((c & 0x1F) * 255 / 31);
            bgr[x * 3 + 0] = b;
            bgr[x * 3 + 1] = g;
            bgr[x * 3 + 2] = r;
        }
        if (fwrite(bgr, 1, sizeof(bgr), fp) != sizeof(bgr)) {
            fclose(fp);
            return false;
        }
    }

    fclose(fp);
    return true;
}

bool hal_screenshot_auto_sd(hal_scanline_cb_t row_cb, void *ctx, char *out_path, size_t out_sz)
{
    const char *dir = hal_adv_sd_mounted() ? "/sd/screenshots" : "/tmp";
#ifdef ESP_PLATFORM
    if (!hal_adv_sd_mounted()) {
        if (out_path && out_sz) snprintf(out_path, out_sz, "No SD card");
        return false;
    }
#endif
    mkdir(dir, 0775);

    char path[96];
    for (int idx = 1; idx <= 999; idx++) {
        snprintf(path, sizeof(path), "%s/shot_%03d.bmp", dir, idx);
        FILE *probe = fopen(path, "rb");
        if (probe) {
            fclose(probe);
            continue;
        }
        bool ok = hal_screenshot_capture_bmp(path, row_cb, ctx);
        if (ok && out_path && out_sz) {
            snprintf(out_path, out_sz, "%s", path);
        }
        return ok;
    }
    return false;
}
