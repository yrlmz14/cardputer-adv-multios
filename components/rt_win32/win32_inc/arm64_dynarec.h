#ifndef WIN32HLE_ARM64_DYNAREC_H
#define WIN32HLE_ARM64_DYNAREC_H

#include "cpu.h"
#include <stdbool.h>

typedef struct { bool enabled; bool dump_jit; } DynarecStub;
typedef struct { uint32_t x86_size; } TranslationBlock;
static const DynarecStub g_dynarec = { false, false };

static inline TranslationBlock *arm64_dynarec_find(uint32_t eip) { (void)eip; return NULL; }
static inline TranslationBlock *arm64_dynarec_compile(CPUState *c, uint32_t eip) { (void)c; (void)eip; return NULL; }
static inline void arm64_dynarec_exec(CPUState *c, TranslationBlock *tb) { (void)c; (void)tb; }

#endif
