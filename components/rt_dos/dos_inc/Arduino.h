#ifndef DOS_ARDUINO_COMPAT_H
#define DOS_ARDUINO_COMPAT_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <math.h>
#include "hal_adv.h"

#ifndef LOW
#define LOW  0
#define HIGH 1
#endif
#ifndef PROGMEM
#define PROGMEM
#endif
#ifndef pgm_read_byte
#define pgm_read_byte(addr) (*(const uint8_t *)(addr))
#endif
#ifndef pgm_read_word
#define pgm_read_word(addr) (*(const uint16_t *)(addr))
#endif
#ifndef pgm_read_dword
#define pgm_read_dword(addr) (*(const uint32_t *)(addr))
#endif

static inline unsigned long millis(void) { return (unsigned long)(hal_time_us() / 1000ULL); }
static inline unsigned long micros(void) { return (unsigned long)hal_time_us(); }
static inline void delay(unsigned long ms) { hal_sleep_ms((uint32_t)ms); }
static inline void delayMicroseconds(unsigned int us) { hal_sleep_ns((uint64_t)us * 1000ULL); }
static inline void yield(void) {}

#ifndef min
#define min(a, b) ((a) < (b) ? (a) : (b))
#endif
#ifndef max
#define max(a, b) ((a) > (b) ? (a) : (b))
#endif

#ifdef __cplusplus
struct DosSerialShim {
    int printf(const char *fmt, ...) { (void)fmt; return 0; }
    void print(const char *s) { (void)s; }
    void println(const char *s = "") { (void)s; }
};
static DosSerialShim Serial;
#endif

#endif /* DOS_ARDUINO_COMPAT_H */
