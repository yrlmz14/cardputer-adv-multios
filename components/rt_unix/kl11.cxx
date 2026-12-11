#include <stdint.h>
#include <stdio.h>
#include "avr11.h"
#include "kb11.h"
#include "kl11.h"
#include "hal_adv.h"
#include "jev_engine.h"

extern KB11 cpu;
extern volatile bool g_unix_exit_req;

KL11::KL11() : rcsr(0), rbuf(0), xcsr(0x80), xbuf(0), count(0), iflag(0) {}

void KL11::clearterminal() {
    rcsr = 0;
    xcsr = 0x80;
    rbuf = 0;
    xbuf = 0;
    count = 0;
    iflag = 0;
}

void KL11::serial_putchar(char c) {
    if (c == 0) return;
    hal_term_write(&c, 1);
    hal_term_flush();
}

char KL11::serial_getchar() {
    uint8_t ch = 0;
    if (hal_kbd_read(&ch, 1, 0) > 0) {
        if (ch == ADV_KEY_HOTKEY_MENU) {
            g_unix_exit_req = true;
            return 0;
        }
        if (ch == ADV_KEY_HOTKEY_JEV) {
            hal_kbd_clear_hotkeys();
            char jcmd[48];
            if (jev_run_hud_assistant(JEV_DOMAIN_LINUX, jcmd, sizeof(jcmd)) && jcmd[0]) {
                hal_kbd_inject_str(jcmd);
                hal_kbd_inject_str("\n");
            }
            return 0;
        }
        if (ch == ADV_KEY_HOTKEY_SHOT) {
            auto cb = [](uint16_t y, uint16_t *out320, void *) { hal_term_render_scanline(y, out320); };
            char spath[80];
            bool ok = hal_screenshot_auto_sd(cb, NULL, spath, sizeof(spath));
            hal_hud_status("UNIX Screenshot", ok ? "Saved BMP!" : "Capture Failed",
                           ok ? spath : "Check microSD", "Continuing...");
            return 0;
        }
        if (ch == '\n') ch = '\r'; /* UNIX V6 expects CR on KL11 console */
        return (char)ch;
    }
    return 0;
}

void KL11::poll() {
    if (!rcvrdone()) {
        if ((++count & 7u) == 0) {
            char ch = serial_getchar();
            if (ch != 0) {
                rbuf = (uint16_t)(ch & 0x7f);
                rcsr |= 0x80;
                if (rcsr & 0x40) {
                    cpu.interrupt(INTTTYIN, 4);
                }
            }
        }
    }

    if (xbuf) {
        xcsr |= 0x80;
        xbuf = 0;
        if (xcsr & 0x40) {
            cpu.interrupt(INTTTYOUT, 4);
        }
    } else if (iflag == 1) {
        cpu.interrupt(INTTTYOUT, 4);
        iflag = 2;
    }
}

uint16_t KL11::read16(uint32_t a) {
    switch (a) {
    case 0777560: return rcsr;
    case 0777562: rcsr &= ~0x80; return rbuf;
    case 0777564: return xcsr;
    case 0777566: return xbuf;
    default:      trap(INTBUS);
    }
    return 0;
}

void KL11::write16(uint32_t a, uint16_t v) {
    switch (a) {
    case 0777560:
        rcsr = (uint16_t)((rcsr & 0200) ^ (v & ~0200));
        break;
    case 0777562:
        rcsr &= ~0x80;
        break;
    case 0777564:
        xcsr = (uint16_t)((xcsr & 0200) ^ (v & ~0200));
        if ((xcsr & 0300) == 0300 && iflag == 0) iflag = 1;
        if (iflag == 2) iflag = 0;
        break;
    case 0777566:
        xbuf = (uint8_t)(v & 0x7f);
        serial_putchar((char)xbuf);
        xbuf |= 0200;
        xcsr &= ~0x80;
        iflag = 0;
        break;
    default:
        trap(INTBUS);
    }
}
