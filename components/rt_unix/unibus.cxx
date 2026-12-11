#include <cstdlib>
#include <stdint.h>
#include <stdio.h>
#include "avr11.h"
#include "kb11.h"
#include "unibus.h"

extern KB11 cpu;

void UNIBUS::write16(const uint32_t a, const uint16_t v) {
    if (a & 1) {
        trap(INTBUS);
    }
    if (a < MEMSIZE) {
        core[a >> 1] = v;
        return;
    }
    switch (a & ~077) {
    case 0777400:
        rk11.write16(a, v);
        return;
    case 0777500:
        switch (a) {
        case 0777546:
            kw11.write16(a, v);
            return;
        case 0777572:
            cpu.mmu.SR[0] = v;
            return;
        case 0777574:
            cpu.mmu.SR[1] = v;
            return;
        case 0777576:
            return;
        case 0777560:
        case 0777562:
        case 0777564:
        case 0777566:
            cons.write16(a, v);
            return;
        default:
            trap(INTBUS);
        }
    case 0772200:
    case 0772300:
    case 0777600:
        cpu.mmu.write16(a, v);
        return;
    default:
        trap(INTBUS);
    }
}

uint16_t UNIBUS::read16(const uint32_t a) {
    if (a & 1) {
        trap(INTBUS);
    }
    if (a < MEMSIZE) {
        return core[a >> 1];
    }
    switch (a & ~077) {
    case 0777400:
        return rk11.read16(a);
    case 0777500:
        switch (a) {
        case 0777546:
            return kw11.read16(a);
        case 0777572:
            return cpu.mmu.SR[0];
        case 0777574:
            return cpu.mmu.SR[1];
        case 0777576:
            return cpu.mmu.SR[2];
        case 0777560:
        case 0777562:
        case 0777564:
        case 0777566:
            return cons.read16(a);
        default:
            trap(INTBUS);
        }
    case 0772200:
    case 0772300:
    case 0777600:
        return cpu.mmu.read16(a);
    default:
        trap(INTBUS);
    }
    return 0;
}

void UNIBUS::reset() {
    cons.clearterminal();
    rk11.reset();
    kw11.write16(0777546, 0x00);
    cpu.mmu.SR[0] = 0;
}
