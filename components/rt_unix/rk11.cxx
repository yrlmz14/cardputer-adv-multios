#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "avr11.h"
#include "kb11.h"
#include "rk11.h"

extern KB11 cpu;
#define SETMASK(l, r, m) l = (((l)&~(m)) | ((r)&(m)))

enum RKERROR {
    RKOVR = (1 << 14),
    RKNXD = (1 << 7),
    RKNXC = (1 << 6),
    RKNXS = (1 << 5)
};

uint16_t RK11::read16(const uint32_t a) {
    switch (a) {
    case 0777400: return rkds;
    case 0777402: return rker;
    case 0777404: return rkcs & 0xfffe;
    case 0777406: return rkwc;
    case 0777410: return rkba;
    case 0777412: return rkda;
    default:      trap(INTBUS);
    }
    return 0;
}

void RK11::rknotready() {
    rkds &= ~(1 << 6);
    rkcs &= ~(1 << 7);
}

void RK11::rkready() {
    rkds |= 1 << 6;
    rkcs |= 1 << 7;
    rkcs &= ~1;
}

void RK11::step() {
    if ((rkcs & 01) == 0) return;
    rkcs &= ~0x2000;
    switch ((rkcs >> 1) & 7) {
    case 0:
        reset();
        break;
    case 1: /* write */
    case 2: /* read */
    case 3:
        rknotready();
        seek();
        readwrite();
        return;
    case 6:
        rker = 0;
        /* fallthrough */
    case 4:
        rknotready();
        if (drive != 0) {
            rker |= RKNXD;
            rkready();
            if (rkcs & (1 << 6)) cpu.interrupt(INTRK, 5);
            return;
        }
        seek();
        rkcs |= 0x2000 | 0x80;
        rkready();
        if (rkcs & (1 << 6)) cpu.interrupt(INTRK, 5);
        break;
    case 5:
    case 7:
    default:
        rkready();
        break;
    }
}

void RK11::readwrite() {
    if (rkwc == 0) {
        rkready();
        if (rkcs & (1 << 6)) cpu.interrupt(INTRK, 5);
        return;
    }
    if (rkdelay++ < 16) return;
    rkdelay = 0;

    if (!rk05) {
        rker |= RKNXD;
        rkready();
        if (rkcs & (1 << 6)) cpu.interrupt(INTRK, 5);
        return;
    }

    bool w = ((rkcs >> 1) & 7) == 1;
    uint8_t secbuf[512];
    int i;

    if (w) {
        memset(secbuf, 0, sizeof(secbuf));
        for (i = 0; i < 256 && rkwc != 0; i++) {
            rkba18 = rkba | ((rkcs & 060) << 12);
            uint16_t val = cpu.unibus.read16(rkba18);
            secbuf[i * 2]     = (uint8_t)(val & 0xff);
            secbuf[i * 2 + 1] = (uint8_t)(val >> 8);
            rkba += 2;
            rkwc++;
            if (rkba == 0) SETMASK(rkcs, rkcs + 020, 060);
        }
        fwrite(secbuf, 1, 512, rk05);
        fflush(rk05);
    } else {
        memset(secbuf, 0, sizeof(secbuf));
        (void)fread(secbuf, 1, 512, rk05);
        for (i = 0; i < 256 && rkwc != 0; i++) {
            rkba18 = rkba | ((rkcs & 060) << 12);
            uint16_t val = (uint16_t)secbuf[i * 2] | ((uint16_t)secbuf[i * 2 + 1] << 8);
            cpu.unibus.write16(rkba18, val);
            rkba += 2;
            rkwc++;
            if (rkba == 0) SETMASK(rkcs, rkcs + 020, 060);
        }
    }

    sector++;
    if (sector > 013) {
        sector = 0;
        surface++;
        if (surface > 1) {
            surface = 0;
            cylinder++;
            if (cylinder > 0312) {
                rker |= RKOVR;
                rkready();
                return;
            }
        }
    }
    rkda = (uint16_t)((cylinder << 5) | (surface << 4) | sector);
}

void RK11::seek() {
    const long pos = (long)((cylinder * 24 + surface * 12 + sector) * 512);
    rkda = (uint16_t)((cylinder << 5) | (surface << 4) | sector);
    if (rk05) fseek(rk05, pos, SEEK_SET);
}

void RK11::write16(const uint32_t a, const uint16_t v) {
    switch (a) {
    case 0777404: rkcs = (v & ~0xf080) | (rkcs & 0xf080); break;
    case 0777406: rkwc = v; break;
    case 0777410: rkba = v; break;
    case 0777412:
        rkda = v;
        drive = v >> 13;
        cylinder = (v >> 5) & 0377;
        surface = (v >> 4) & 1;
        sector = v & 15;
        break;
    default: break;
    }
}

void RK11::reset() {
    rkds = 04700;
    rker = 0;
    rkcs = 0200;
    rkwc = 0;
    rkba = 0;
    rkda = 0;
    drive = cylinder = surface = sector = 0;
    rkdelay = 0;
}
