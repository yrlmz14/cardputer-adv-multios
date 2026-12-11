#ifndef HAL_CARDPUTER_H
#define HAL_CARDPUTER_H

/* Adapter mapping cardputer-i386-hle HAL calls onto unified hal_adv (320x240 ILI9341) */
#include "hal_adv.h"

#define CARDPUTER_LCD_WIDTH   ADV_LCD_W
#define CARDPUTER_LCD_HEIGHT  ADV_LCD_H
#define CARDPUTER_TERM_COLS   ADV_TERM_COLS
#define CARDPUTER_TERM_ROWS   ADV_TERM_ROWS

static inline void hal_lcd_blit_scanline(uint16_t y, const uint16_t *rgb565_pixels) {
    hal_disp_blit_scanline(y, rgb565_pixels);
}

static inline bool hal_sd_mounted(void) {
    return hal_adv_sd_mounted();
}

#endif /* HAL_CARDPUTER_H */
