#ifndef _CARDPUTER_DISPLAY_H
#define _CARDPUTER_DISPLAY_H

#include "gbConfig.h"
#include <stdint.h>
#include <stdbool.h>

extern unsigned short int gb_palette_rgb565[16];
extern unsigned short int gb_palette_text_rgb565[16];
extern unsigned char *gb_frame_buffer;

void cardputer_display_init(void);
void tft_blit_scaled(bool emulated_graphics_mode);
void init_tft_palette(void);
void cardputer_display_clear(unsigned char color_index);
void cardputer_update(void);
void cardputer_display_update_mode_button(void);
bool cardputer_display_navigation_active(void);
void tft_log(const char *msg);
void tft_log_num(const char *msg, unsigned long num);

void InitPaletaCGA(void);
void InitPaletaCGA2(void);
void InitPaletaCGAgray(void);
void InitPaletaPCJR(void);

#endif
