#ifndef CARDPUTER86_FAKE86_MOUSE_H
#define CARDPUTER86_FAKE86_MOUSE_H

#include <stdint.h>

struct Fake86MouseRegisters {
    uint16_t ax;
    uint16_t bx;
    uint16_t cx;
    uint16_t dx;
    uint16_t si;
    uint16_t di;
    uint16_t es;
};

struct Fake86MouseCallback {
    uint16_t event_flags;
    uint16_t buttons;
    uint16_t x;
    uint16_t y;
    int16_t delta_x;
    int16_t delta_y;
    uint16_t segment;
    uint16_t offset;
};

void fake86_mouse_reset(void);
void fake86_mouse_move(int16_t dx, int16_t dy);
void fake86_mouse_set_buttons(bool left, bool right);
bool fake86_mouse_visible(void);
uint16_t fake86_mouse_x(void);
uint16_t fake86_mouse_y(void);

// Returns true when the INT 33h function was handled locally.
bool fake86_mouse_interrupt(Fake86MouseRegisters *registers);
bool fake86_mouse_take_callback(Fake86MouseCallback *callback);
void fake86_mouse_callback_returned(void);

#endif
