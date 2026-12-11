#include "fake86_mouse.h"

namespace {
struct MouseState {
    bool visible;
    bool left;
    bool right;
    uint16_t x;
    uint16_t y;
    uint16_t min_x;
    uint16_t max_x;
    uint16_t min_y;
    uint16_t max_y;
    int16_t delta_x;
    int16_t delta_y;
    uint16_t press_x[2];
    uint16_t press_y[2];
    uint16_t release_x[2];
    uint16_t release_y[2];
    uint16_t presses[2];
    uint16_t releases[2];
    uint16_t callback_mask;
    uint16_t callback_segment;
    uint16_t callback_offset;
    uint16_t pending_events;
    bool callback_active;
};

MouseState mouse;

uint16_t clamp(uint16_t value, uint16_t min_value, uint16_t max_value) {
    if (value < min_value) return min_value;
    if (value > max_value) return max_value;
    return value;
}

void set_button(uint8_t index, bool down) {
    bool *button = index == 0 ? &mouse.left : &mouse.right;
    if (*button == down) return;
    *button = down;
    if (down) {
        ++mouse.presses[index];
        mouse.press_x[index] = mouse.x;
        mouse.press_y[index] = mouse.y;
        mouse.pending_events |= index == 0 ? 0x0002 : 0x0008;
    } else {
        ++mouse.releases[index];
        mouse.release_x[index] = mouse.x;
        mouse.release_y[index] = mouse.y;
        mouse.pending_events |= index == 0 ? 0x0004 : 0x0010;
    }
}

uint16_t button_mask(void) {
    return (mouse.left ? 1 : 0) | (mouse.right ? 2 : 0);
}
} // namespace

void fake86_mouse_reset(void) {
    mouse = {};
    mouse.min_x = 0;
    mouse.max_x = 639;
    mouse.min_y = 0;
    mouse.max_y = 199;
    mouse.x = 319;
    mouse.y = 99;
}

void fake86_mouse_move(int16_t dx, int16_t dy) {
    const uint16_t old_x = mouse.x;
    const uint16_t old_y = mouse.y;
    const int32_t next_x = (int32_t)mouse.x + dx;
    const int32_t next_y = (int32_t)mouse.y + dy;
    const uint16_t x = clamp((uint16_t)(next_x < 0 ? 0 : next_x), mouse.min_x, mouse.max_x);
    const uint16_t y = clamp((uint16_t)(next_y < 0 ? 0 : next_y), mouse.min_y, mouse.max_y);
    mouse.delta_x += (int16_t)x - (int16_t)mouse.x;
    mouse.delta_y += (int16_t)y - (int16_t)mouse.y;
    mouse.x = x;
    mouse.y = y;
    if (x != old_x || y != old_y) mouse.pending_events |= 0x0001;
}

void fake86_mouse_set_buttons(bool left, bool right) {
    set_button(0, left);
    set_button(1, right);
}

bool fake86_mouse_visible(void) { return mouse.visible; }
uint16_t fake86_mouse_x(void) { return mouse.x; }
uint16_t fake86_mouse_y(void) { return mouse.y; }

bool fake86_mouse_interrupt(Fake86MouseRegisters *r) {
    if (!r) return false;
    switch (r->ax) {
        case 0x0000: // Reset driver and report two buttons.
            fake86_mouse_reset();
            r->ax = 0xFFFF;
            r->bx = 2;
            return true;
        case 0x0001: mouse.visible = true; return true;
        case 0x0002: mouse.visible = false; return true;
        case 0x0003: // Get position and button status.
            r->bx = button_mask(); r->cx = mouse.x; r->dx = mouse.y; return true;
        case 0x0004: // Set position.
            mouse.x = clamp(r->cx, mouse.min_x, mouse.max_x);
            mouse.y = clamp(r->dx, mouse.min_y, mouse.max_y);
            return true;
        case 0x0005: // Get button press data, BX selects 0=left, 1=right.
        case 0x0006: { // Get button release data.
            const uint8_t index = r->bx & 1;
            const bool press = r->ax == 0x0005;
            r->ax = button_mask();
            r->bx = press ? mouse.presses[index] : mouse.releases[index];
            r->cx = press ? mouse.press_x[index] : mouse.release_x[index];
            r->dx = press ? mouse.press_y[index] : mouse.release_y[index];
            if (press) mouse.presses[index] = 0;
            else mouse.releases[index] = 0;
            return true;
        }
        case 0x0007: // Set horizontal range.
            mouse.min_x = r->cx; mouse.max_x = r->dx;
            if (mouse.min_x > mouse.max_x) mouse.max_x = mouse.min_x;
            mouse.x = clamp(mouse.x, mouse.min_x, mouse.max_x);
            return true;
        case 0x0008: // Set vertical range.
            mouse.min_y = r->cx; mouse.max_y = r->dx;
            if (mouse.min_y > mouse.max_y) mouse.max_y = mouse.min_y;
            mouse.y = clamp(mouse.y, mouse.min_y, mouse.max_y);
            return true;
        case 0x000C: // Register a user event handler called with RETF.
            mouse.callback_mask = r->cx;
            mouse.callback_segment = r->es;
            mouse.callback_offset = r->dx;
            mouse.pending_events = 0;
            return true;
        case 0x0009: // Define graphics cursor; the device draws a fixed crosshair.
        case 0x000A: // Define text cursor; no-op for the fixed overlay cursor.
        case 0x000F: // Set mickey-to-pixel ratio.
        case 0x0010: // Define conditional-off region.
        case 0x001A: // Set sensitivity.
        case 0x001B: // Set interrupt rate.
        case 0x001C: // Set display page.
        case 0x001D: // Get display page.
        case 0x001E: // Disable driver.
        case 0x001F: // Enable driver.
        case 0x0020: // Reset driver.
            return true;
        case 0x0014: { // Exchange user event handler.
            const uint16_t old_mask = mouse.callback_mask;
            const uint16_t old_segment = mouse.callback_segment;
            const uint16_t old_offset = mouse.callback_offset;
            mouse.callback_mask = r->cx;
            mouse.callback_segment = r->es;
            mouse.callback_offset = r->dx;
            r->cx = old_mask;
            r->es = old_segment;
            r->dx = old_offset;
            mouse.pending_events = 0;
            return true;
        }
        case 0x000B: // Read and clear motion counters.
            r->cx = (uint16_t)mouse.delta_x;
            r->dx = (uint16_t)mouse.delta_y;
            mouse.delta_x = mouse.delta_y = 0;
            return true;
        case 0x0015: // State save area size. State serialization is not needed.
            r->bx = 0;
            return true;
        case 0x0021: // Software reset.
            fake86_mouse_reset();
            return true;
        case 0x0024: // Get driver version/type/IRQ: Microsoft-compatible 6.00.
            r->bx = 0x0600;
            r->cx = 0x0002; // PS/2-style two-button mouse type.
            return true;
        default:
            return false;
    }
}

bool fake86_mouse_take_callback(Fake86MouseCallback *callback) {
    if (!callback || mouse.callback_active || mouse.callback_mask == 0 ||
        mouse.pending_events == 0) return false;
    const uint16_t events = mouse.pending_events;
    if ((events & mouse.callback_mask) == 0) return false;
    mouse.pending_events = 0;
    callback->event_flags = events;
    callback->buttons = button_mask();
    callback->x = mouse.x;
    callback->y = mouse.y;
    callback->delta_x = mouse.delta_x;
    callback->delta_y = mouse.delta_y;
    callback->segment = mouse.callback_segment;
    callback->offset = mouse.callback_offset;
    mouse.delta_x = mouse.delta_y = 0;
    mouse.callback_active = true;
    return true;
}

void fake86_mouse_callback_returned(void) { mouse.callback_active = false; }
