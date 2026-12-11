#pragma once
#include "kl11.h"
#include "rk11.h"
#include "kw11.h"
#include <stdint.h>

const uint32_t IOBASE_18BIT = 0760000;
const uint32_t MEMSIZE = 144 * 1024; /* Uses g_shared_arena (0 extra static SRAM) */

class UNIBUS {
  public:
    uint16_t *core;

    KL11 cons;
    RK11 rk11;
    KW11 kw11;

    void write16(uint32_t a, uint16_t v);
    uint16_t read16(uint32_t a);
    void reset();
};