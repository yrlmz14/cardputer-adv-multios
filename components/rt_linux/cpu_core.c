#include "cpu_core.h"
#include "linux_hle.h"
#include <string.h>
#include <stdio.h>

static const uint8_t parity_table[256] = {
    1,0,0,1,0,1,1,0,0,1,1,0,1,0,0,1,0,1,1,0,1,0,0,1,1,0,0,1,0,1,1,0,
    0,1,1,0,1,0,0,1,1,0,0,1,0,1,1,0,1,0,0,1,0,1,1,0,0,1,1,0,1,0,0,1,
    0,1,1,0,1,0,0,1,1,0,0,1,0,1,1,0,1,0,0,1,0,1,1,0,0,1,1,0,1,0,0,1,
    1,0,0,1,0,1,1,0,0,1,1,0,1,0,0,1,0,1,1,0,1,0,0,1,1,0,0,1,0,1,1,0,
    0,1,1,0,1,0,0,1,1,0,0,1,0,1,1,0,1,0,0,1,0,1,1,0,0,1,1,0,1,0,0,1,
    1,0,0,1,0,1,1,0,0,1,1,0,1,0,0,1,0,1,1,0,1,0,0,1,1,0,0,1,0,1,1,0,
    1,0,0,1,0,1,1,0,0,1,1,0,1,0,0,1,0,1,1,0,1,0,0,1,1,0,0,1,0,1,1,0,
    0,1,1,0,1,0,0,1,1,0,0,1,0,1,1,0,1,0,0,1,0,1,1,0,0,1,1,0,1,0,0,1
};

static inline uint32_t mask_bits(int size)
{
    return (size == 1) ? 0xFFu : (size == 2) ? 0xFFFFu : 0xFFFFFFFFu;
}

static inline uint32_t sign_bit(int size)
{
    return (size == 1) ? 0x80u : (size == 2) ? 0x8000u : 0x80000000u;
}

static inline int32_t sign_ext(uint32_t v, int size)
{
    if (size == 1) return (int8_t)(v & 0xFFu);
    if (size == 2) return (int16_t)(v & 0xFFFFu);
    return (int32_t)v;
}

static void set_flags_zsp(cpu_state_t *cpu, uint32_t res, int size)
{
    res &= mask_bits(size);
    uint32_t f = cpu->eflags & ~(EFLAGS_ZF | EFLAGS_SF | EFLAGS_PF);
    if (res == 0) f |= EFLAGS_ZF;
    if (res & sign_bit(size)) f |= EFLAGS_SF;
    if (parity_table[res & 0xFFu]) f |= EFLAGS_PF;
    cpu->eflags = f;
}

static uint32_t alu_add(cpu_state_t *cpu, uint32_t a, uint32_t b, uint32_t cin, int size)
{
    uint32_t m = mask_bits(size);
    uint32_t s = sign_bit(size);
    a &= m; b &= m;
    uint64_t r64 = (uint64_t)a + (uint64_t)b + (uint64_t)cin;
    uint32_t r = (uint32_t)r64 & m;

    uint32_t f = cpu->eflags & ~(EFLAGS_CF | EFLAGS_OF | EFLAGS_AF | EFLAGS_ZF | EFLAGS_SF | EFLAGS_PF);
    if (r64 > m) f |= EFLAGS_CF;
    if (((a ^ r) & (b ^ r)) & s) f |= EFLAGS_OF;
    if (((a ^ b ^ r) & 0x10u)) f |= EFLAGS_AF;
    if (r == 0) f |= EFLAGS_ZF;
    if (r & s) f |= EFLAGS_SF;
    if (parity_table[r & 0xFFu]) f |= EFLAGS_PF;
    cpu->eflags = f;
    return r;
}

static uint32_t alu_sub(cpu_state_t *cpu, uint32_t a, uint32_t b, uint32_t bin, int size)
{
    uint32_t m = mask_bits(size);
    uint32_t s = sign_bit(size);
    a &= m; b &= m;
    uint64_t r64 = (uint64_t)a - (uint64_t)b - (uint64_t)bin;
    uint32_t r = (uint32_t)r64 & m;

    uint32_t f = cpu->eflags & ~(EFLAGS_CF | EFLAGS_OF | EFLAGS_AF | EFLAGS_ZF | EFLAGS_SF | EFLAGS_PF);
    if ((uint64_t)a < (uint64_t)b + (uint64_t)bin) f |= EFLAGS_CF;
    if (((a ^ b) & (a ^ r)) & s) f |= EFLAGS_OF;
    if (((a ^ b ^ r) & 0x10u)) f |= EFLAGS_AF;
    if (r == 0) f |= EFLAGS_ZF;
    if (r & s) f |= EFLAGS_SF;
    if (parity_table[r & 0xFFu]) f |= EFLAGS_PF;
    cpu->eflags = f;
    return r;
}

static uint32_t alu_logic(cpu_state_t *cpu, uint32_t r, int size)
{
    cpu->eflags &= ~(EFLAGS_CF | EFLAGS_OF | EFLAGS_AF);
    set_flags_zsp(cpu, r, size);
    return r & mask_bits(size);
}

static bool eval_cc(const cpu_state_t *cpu, uint8_t cc)
{
    uint32_t f = cpu->eflags;
    bool cf = (f & EFLAGS_CF) != 0;
    bool pf = (f & EFLAGS_PF) != 0;
    bool zf = (f & EFLAGS_ZF) != 0;
    bool sf = (f & EFLAGS_SF) != 0;
    bool of = (f & EFLAGS_OF) != 0;

    switch (cc & 0x0Fu) {
        case 0x0: return of;                  /* O */
        case 0x1: return !of;                 /* NO */
        case 0x2: return cf;                  /* B/C */
        case 0x3: return !cf;                 /* AE/NC */
        case 0x4: return zf;                  /* E/Z */
        case 0x5: return !zf;                 /* NE/NZ */
        case 0x6: return cf || zf;            /* BE */
        case 0x7: return !cf && !zf;          /* A */
        case 0x8: return sf;                  /* S */
        case 0x9: return !sf;                 /* NS */
        case 0xA: return pf;                  /* P */
        case 0xB: return !pf;                 /* NP */
        case 0xC: return sf != of;            /* L */
        case 0xD: return sf == of;            /* GE */
        case 0xE: return zf || (sf != of);    /* LE */
        case 0xF: return !zf && (sf == of);   /* G */
    }
    return false;
}

static inline uint32_t read_reg(const cpu_state_t *cpu, int reg, int size)
{
    if (size == 1) {
        if (reg < 4) return cpu->regs[reg] & 0xFFu;
        return (cpu->regs[reg - 4] >> 8) & 0xFFu;
    }
    if (size == 2) return cpu->regs[reg] & 0xFFFFu;
    return cpu->regs[reg];
}

static inline void write_reg(cpu_state_t *cpu, int reg, int size, uint32_t val)
{
    if (size == 1) {
        if (reg < 4) {
            cpu->regs[reg] = (cpu->regs[reg] & ~0xFFu) | (val & 0xFFu);
        } else {
            cpu->regs[reg - 4] = (cpu->regs[reg - 4] & ~0xFF00u) | ((val & 0xFFu) << 8);
        }
    } else if (size == 2) {
        cpu->regs[reg] = (cpu->regs[reg] & ~0xFFFFu) | (val & 0xFFFFu);
    } else {
        cpu->regs[reg] = val;
    }
}

static inline uint32_t read_mem(const cpu_state_t *cpu, uint32_t va, int size, bool *ok)
{
    if (size == 1) return guest_read8(cpu->mem, va, ok);
    if (size == 2) return guest_read16(cpu->mem, va, ok);
    return guest_read32(cpu->mem, va, ok);
}

static inline void write_mem(const cpu_state_t *cpu, uint32_t va, int size, uint32_t val, bool *ok)
{
    if (size == 1) guest_write8(cpu->mem, va, (uint8_t)val, ok);
    else if (size == 2) guest_write16(cpu->mem, va, (uint16_t)val, ok);
    else guest_write32(cpu->mem, va, val, ok);
}

static inline uint8_t fetch8(cpu_state_t *cpu, bool *ok)
{
    uint8_t v = guest_read8(cpu->mem, cpu->eip, ok);
    cpu->eip += 1;
    return v;
}

static inline uint16_t fetch16(cpu_state_t *cpu, bool *ok)
{
    uint16_t v = guest_read16(cpu->mem, cpu->eip, ok);
    cpu->eip += 2;
    return v;
}

static inline uint32_t fetch32(cpu_state_t *cpu, bool *ok)
{
    uint32_t v = guest_read32(cpu->mem, cpu->eip, ok);
    cpu->eip += 4;
    return v;
}

static inline uint32_t fetch_imm(cpu_state_t *cpu, int size, bool *ok)
{
    if (size == 1) return fetch8(cpu, ok);
    if (size == 2) return fetch16(cpu, ok);
    return fetch32(cpu, ok);
}

static inline void push_val(cpu_state_t *cpu, int size, uint32_t val, bool *ok)
{
    cpu->esp -= (uint32_t)size;
    write_mem(cpu, cpu->esp, size, val, ok);
}

static inline uint32_t pop_val(cpu_state_t *cpu, int size, bool *ok)
{
    uint32_t v = read_mem(cpu, cpu->esp, size, ok);
    cpu->esp += (uint32_t)size;
    return v;
}

typedef struct {
    bool     is_mem;
    uint32_t addr_or_reg;
} modrm_rm_t;

static modrm_rm_t decode_modrm(cpu_state_t *cpu, uint8_t modrm, uint32_t seg_base, bool *ok)
{
    modrm_rm_t out;
    uint8_t mod = (modrm >> 6) & 3;
    uint8_t rm  = modrm & 7;

    if (mod == 3) {
        out.is_mem = false;
        out.addr_or_reg = rm;
        return out;
    }

    out.is_mem = true;
    uint32_t addr = 0;

    if (rm == 4) {
        /* SIB byte */
        uint8_t sib = fetch8(cpu, ok);
        uint8_t scale = (sib >> 6) & 3;
        uint8_t index = (sib >> 3) & 7;
        uint8_t base  = sib & 7;

        if (base == 5 && mod == 0) {
            addr = fetch32(cpu, ok);
        } else {
            addr = cpu->regs[base];
        }
        if (index != 4) {
            addr += cpu->regs[index] << scale;
        }
    } else if (rm == 5 && mod == 0) {
        addr = fetch32(cpu, ok);
    } else {
        addr = cpu->regs[rm];
    }

    if (mod == 1) {
        addr += (uint32_t)(int32_t)(int8_t)fetch8(cpu, ok);
    } else if (mod == 2) {
        addr += fetch32(cpu, ok);
    }

    out.addr_or_reg = addr + seg_base;
    return out;
}

static inline uint32_t read_rm(const cpu_state_t *cpu, modrm_rm_t rm, int size, bool *ok)
{
    if (!rm.is_mem) return read_reg(cpu, (int)rm.addr_or_reg, size);
    return read_mem(cpu, rm.addr_or_reg, size, ok);
}

static inline void write_rm(cpu_state_t *cpu, modrm_rm_t rm, int size, uint32_t val, bool *ok)
{
    if (!rm.is_mem) write_reg(cpu, (int)rm.addr_or_reg, size, val);
    else write_mem(cpu, rm.addr_or_reg, size, val, ok);
}

static uint32_t do_alu_op(cpu_state_t *cpu, int op, uint32_t a, uint32_t b, int size, bool *write_back)
{
    *write_back = true;
    switch (op & 7) {
        case 0: return alu_add(cpu, a, b, 0, size);
        case 1: return alu_logic(cpu, a | b, size);
        case 2: return alu_add(cpu, a, b, (cpu->eflags & EFLAGS_CF) ? 1u : 0u, size);
        case 3: return alu_sub(cpu, a, b, (cpu->eflags & EFLAGS_CF) ? 1u : 0u, size);
        case 4: return alu_logic(cpu, a & b, size);
        case 5: return alu_sub(cpu, a, b, 0, size);
        case 6: return alu_logic(cpu, a ^ b, size);
        case 7: *write_back = false; return alu_sub(cpu, a, b, 0, size);
    }
    return 0;
}

static uint32_t do_shift_op(cpu_state_t *cpu, int op, uint32_t val, uint8_t cnt, int size)
{
    uint32_t bits = (uint32_t)size * 8u;
    uint32_t m = mask_bits(size);
    uint32_t s = sign_bit(size);
    val &= m;
    cnt &= 0x1Fu;
    if (cnt == 0) return val;

    uint32_t res = val;
    bool cf = false;
    bool of = (cpu->eflags & EFLAGS_OF) != 0;

    switch (op & 7) {
        case 0: /* ROL */
            cnt %= bits;
            if (cnt) {
                res = ((val << cnt) | (val >> (bits - cnt))) & m;
                cf = (res & 1u) != 0;
                of = cf ^ ((res & s) != 0);
            }
            break;
        case 1: /* ROR */
            cnt %= bits;
            if (cnt) {
                res = ((val >> cnt) | (val << (bits - cnt))) & m;
                cf = (res & s) != 0;
                of = ((res & s) != 0) ^ ((res & (s >> 1)) != 0);
            }
            break;
        case 4: /* SHL/SAL */
        case 6:
            if (cnt <= bits) {
                cf = ((val >> (bits - cnt)) & 1u) != 0;
                res = (cnt == bits) ? 0 : ((val << cnt) & m);
                of = cf ^ ((res & s) != 0);
            } else {
                cf = false; res = 0;
            }
            set_flags_zsp(cpu, res, size);
            break;
        case 5: /* SHR */
            if (cnt <= bits) {
                cf = ((val >> (cnt - 1u)) & 1u) != 0;
                res = (cnt == bits) ? 0 : (val >> cnt);
                of = (val & s) != 0;
            } else {
                cf = false; res = 0;
            }
            set_flags_zsp(cpu, res, size);
            break;
        case 7: { /* SAR */
            int32_t sv = sign_ext(val, size);
            if (cnt >= bits) {
                cf = (sv < 0);
                res = (sv < 0) ? m : 0;
            } else {
                cf = ((sv >> (cnt - 1u)) & 1) != 0;
                res = (uint32_t)(sv >> cnt) & m;
            }
            of = false;
            set_flags_zsp(cpu, res, size);
            break;
        }
        default:
            break;
    }

    uint32_t f = cpu->eflags & ~(EFLAGS_CF | EFLAGS_OF);
    if (cf) f |= EFLAGS_CF;
    if (cnt == 1 && of) f |= EFLAGS_OF;
    cpu->eflags = f;
    return res;
}

static int interp_init(cpu_state_t *cpu, void *code_cache, size_t cache_size)
{
    (void)cpu;
    (void)code_cache;
    (void)cache_size;
    return 0;
}

static int interp_run(cpu_state_t *cpu, uint32_t max_cycles)
{
    uint32_t cycles = 0;
    while (cpu->running && (max_cycles == 0 || cycles < max_cycles)) {
        bool ok = true;
        uint32_t start_eip = cpu->eip;
        int op_size = 4;
        uint32_t seg_base = 0;
        uint8_t rep_prefix = 0;

        /* Decode prefixes */
        uint8_t op;
        for (;;) {
            op = fetch8(cpu, &ok);
            if (!ok) goto fault;
            if (op == 0x66) { op_size = 2; continue; }
            if (op == 0x65) { seg_base = cpu->gs_base; continue; }
            if (op == 0xF2 || op == 0xF3) { rep_prefix = op; continue; }
            if (op == 0xF0 || op == 0x2E || op == 0x3E || op == 0x26 || op == 0x36 || op == 0x64) {
                continue;
            }
            break;
        }

        /* 0x00..0x3D: Standard ALU instructions */
        if (op < 0x40 && (op & 7) < 6) {
            int alu_op = (op >> 3) & 7;
            int sz = (op & 1) ? op_size : 1;
            uint8_t sub = op & 7;
            bool wb = true;

            if (sub < 4) {
                uint8_t modrm = fetch8(cpu, &ok);
                int reg = (modrm >> 3) & 7;
                modrm_rm_t rm = decode_modrm(cpu, modrm, seg_base, &ok);
                if (!ok) goto fault;
                if (sub < 2) {
                    /* rm = rm OP reg */
                    uint32_t dst = read_rm(cpu, rm, sz, &ok);
                    uint32_t src = read_reg(cpu, reg, sz);
                    uint32_t res = do_alu_op(cpu, alu_op, dst, src, sz, &wb);
                    if (wb && ok) write_rm(cpu, rm, sz, res, &ok);
                } else {
                    /* reg = reg OP rm */
                    uint32_t dst = read_reg(cpu, reg, sz);
                    uint32_t src = read_rm(cpu, rm, sz, &ok);
                    uint32_t res = do_alu_op(cpu, alu_op, dst, src, sz, &wb);
                    if (wb && ok) write_reg(cpu, reg, sz, res);
                }
            } else {
                /* AL/eAX OP imm */
                uint32_t dst = read_reg(cpu, REG_EAX, sz);
                uint32_t imm = fetch_imm(cpu, sz, &ok);
                uint32_t res = do_alu_op(cpu, alu_op, dst, imm, sz, &wb);
                if (wb && ok) write_reg(cpu, REG_EAX, sz, res);
            }
            if (!ok) goto fault;
            cycles++;
            continue;
        }

        /* 0x40..0x4F: INC / DEC r32 */
        if (op >= 0x40 && op <= 0x4F) {
            int reg = op & 7;
            uint32_t saved_cf = cpu->eflags & EFLAGS_CF;
            uint32_t v = read_reg(cpu, reg, op_size);
            uint32_t r = (op < 0x48) ? alu_add(cpu, v, 1, 0, op_size)
                                     : alu_sub(cpu, v, 1, 0, op_size);
            cpu->eflags = (cpu->eflags & ~EFLAGS_CF) | saved_cf;
            write_reg(cpu, reg, op_size, r);
            cycles++;
            continue;
        }

        /* 0x50..0x5F: PUSH / POP r32 */
        if (op >= 0x50 && op <= 0x57) {
            push_val(cpu, op_size, read_reg(cpu, op & 7, op_size), &ok);
            if (!ok) goto fault;
            cycles++;
            continue;
        }
        if (op >= 0x58 && op <= 0x5F) {
            uint32_t v = pop_val(cpu, op_size, &ok);
            if (!ok) goto fault;
            write_reg(cpu, op & 7, op_size, v);
            cycles++;
            continue;
        }

        /* 0x70..0x7F: Jcc rel8 */
        if (op >= 0x70 && op <= 0x7F) {
            int8_t rel = (int8_t)fetch8(cpu, &ok);
            if (!ok) goto fault;
            if (eval_cc(cpu, op)) cpu->eip += (uint32_t)(int32_t)rel;
            cycles++;
            continue;
        }

        /* 0xB0..0xBF: MOV r, imm */
        if (op >= 0xB0 && op <= 0xBF) {
            int sz = (op < 0xB8) ? 1 : op_size;
            uint32_t imm = fetch_imm(cpu, sz, &ok);
            if (!ok) goto fault;
            write_reg(cpu, op & 7, sz, imm);
            cycles++;
            continue;
        }

        switch (op) {
            case 0x90: /* NOP */
                break;

            case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97: {
                /* XCHG eAX, r */
                int r = op & 7;
                uint32_t a = read_reg(cpu, REG_EAX, op_size);
                uint32_t b = read_reg(cpu, r, op_size);
                write_reg(cpu, REG_EAX, op_size, b);
                write_reg(cpu, r, op_size, a);
                break;
            }

            case 0x98: /* CBW / CWDE */
                if (op_size == 2) write_reg(cpu, REG_EAX, 2, (uint16_t)(int16_t)(int8_t)(cpu->eax & 0xFF));
                else cpu->eax = (uint32_t)(int32_t)(int16_t)(cpu->eax & 0xFFFF);
                break;

            case 0x99: /* CWD / CDQ */
                if (op_size == 2) write_reg(cpu, REG_EDX, 2, (cpu->eax & 0x8000u) ? 0xFFFFu : 0u);
                else cpu->edx = (cpu->eax & 0x80000000u) ? 0xFFFFFFFFu : 0u;
                break;

            case 0x68: { /* PUSH imm32/16 */
                uint32_t imm = fetch_imm(cpu, op_size, &ok);
                if (ok) push_val(cpu, op_size, imm, &ok);
                break;
            }
            case 0x6A: { /* PUSH imm8 sign-extended */
                int32_t imm = (int8_t)fetch8(cpu, &ok);
                if (ok) push_val(cpu, op_size, (uint32_t)imm, &ok);
                break;
            }

            case 0x69:
            case 0x6B: { /* IMUL r, rm, imm */
                uint8_t modrm = fetch8(cpu, &ok);
                int reg = (modrm >> 3) & 7;
                modrm_rm_t rm = decode_modrm(cpu, modrm, seg_base, &ok);
                uint32_t a = read_rm(cpu, rm, op_size, &ok);
                int32_t imm = (op == 0x6B) ? (int8_t)fetch8(cpu, &ok)
                                           : sign_ext(fetch_imm(cpu, op_size, &ok), op_size);
                int64_t prod = (int64_t)sign_ext(a, op_size) * (int64_t)imm;
                write_reg(cpu, reg, op_size, (uint32_t)prod);
                break;
            }

            case 0x80:
            case 0x81:
            case 0x83: { /* ALU rm, imm */
                int sz = (op == 0x80) ? 1 : op_size;
                uint8_t modrm = fetch8(cpu, &ok);
                int alu_op = (modrm >> 3) & 7;
                modrm_rm_t rm = decode_modrm(cpu, modrm, seg_base, &ok);
                uint32_t dst = read_rm(cpu, rm, sz, &ok);
                uint32_t imm = (op == 0x83) ? (uint32_t)(int32_t)(int8_t)fetch8(cpu, &ok)
                                            : fetch_imm(cpu, sz, &ok);
                bool wb = true;
                uint32_t res = do_alu_op(cpu, alu_op, dst, imm, sz, &wb);
                if (wb && ok) write_rm(cpu, rm, sz, res, &ok);
                break;
            }

            case 0x84:
            case 0x85: { /* TEST rm, r */
                int sz = (op == 0x84) ? 1 : op_size;
                uint8_t modrm = fetch8(cpu, &ok);
                int reg = (modrm >> 3) & 7;
                modrm_rm_t rm = decode_modrm(cpu, modrm, seg_base, &ok);
                uint32_t a = read_rm(cpu, rm, sz, &ok);
                uint32_t b = read_reg(cpu, reg, sz);
                alu_logic(cpu, a & b, sz);
                break;
            }

            case 0x86:
            case 0x87: { /* XCHG rm, r */
                int sz = (op == 0x86) ? 1 : op_size;
                uint8_t modrm = fetch8(cpu, &ok);
                int reg = (modrm >> 3) & 7;
                modrm_rm_t rm = decode_modrm(cpu, modrm, seg_base, &ok);
                uint32_t a = read_rm(cpu, rm, sz, &ok);
                uint32_t b = read_reg(cpu, reg, sz);
                write_reg(cpu, reg, sz, a);
                write_rm(cpu, rm, sz, b, &ok);
                break;
            }

            case 0x88: case 0x89: case 0x8A: case 0x8B: { /* MOV */
                int sz = (op & 1) ? op_size : 1;
                uint8_t modrm = fetch8(cpu, &ok);
                int reg = (modrm >> 3) & 7;
                modrm_rm_t rm = decode_modrm(cpu, modrm, seg_base, &ok);
                if (op < 0x8A) {
                    write_rm(cpu, rm, sz, read_reg(cpu, reg, sz), &ok);
                } else {
                    uint32_t v = read_rm(cpu, rm, sz, &ok);
                    if (ok) write_reg(cpu, reg, sz, v);
                }
                break;
            }

            case 0x8D: { /* LEA */
                uint8_t modrm = fetch8(cpu, &ok);
                int reg = (modrm >> 3) & 7;
                modrm_rm_t rm = decode_modrm(cpu, modrm, 0, &ok);
                if (!rm.is_mem) goto fault;
                write_reg(cpu, reg, op_size, rm.addr_or_reg);
                break;
            }

            case 0x8F: { /* POP rm */
                uint8_t modrm = fetch8(cpu, &ok);
                modrm_rm_t rm = decode_modrm(cpu, modrm, seg_base, &ok);
                uint32_t v = pop_val(cpu, op_size, &ok);
                if (ok) write_rm(cpu, rm, op_size, v, &ok);
                break;
            }

            case 0xA0: case 0xA1: { /* MOV AL/eAX, moffs */
                int sz = (op & 1) ? op_size : 1;
                uint32_t addr = fetch32(cpu, &ok) + seg_base;
                uint32_t v = read_mem(cpu, addr, sz, &ok);
                if (ok) write_reg(cpu, REG_EAX, sz, v);
                break;
            }
            case 0xA2: case 0xA3: { /* MOV moffs, AL/eAX */
                int sz = (op & 1) ? op_size : 1;
                uint32_t addr = fetch32(cpu, &ok) + seg_base;
                write_mem(cpu, addr, sz, read_reg(cpu, REG_EAX, sz), &ok);
                break;
            }

            case 0xA4: case 0xA5: { /* MOVS */
                int sz = (op == 0xA4) ? 1 : op_size;
                int32_t step = (cpu->eflags & EFLAGS_DF) ? -sz : sz;
                uint32_t cnt = rep_prefix ? cpu->ecx : 1u;
                while (cnt > 0 && ok) {
                    uint32_t v = read_mem(cpu, cpu->esi, sz, &ok);
                    if (ok) write_mem(cpu, cpu->edi, sz, v, &ok);
                    cpu->esi += (uint32_t)step;
                    cpu->edi += (uint32_t)step;
                    cnt--;
                }
                if (rep_prefix) cpu->ecx = cnt;
                break;
            }

            case 0xA6: case 0xA7: { /* CMPS */
                int sz = (op == 0xA6) ? 1 : op_size;
                int32_t step = (cpu->eflags & EFLAGS_DF) ? -sz : sz;
                uint32_t cnt = rep_prefix ? cpu->ecx : 1u;
                while (cnt > 0 && ok) {
                    uint32_t a = read_mem(cpu, cpu->esi, sz, &ok);
                    uint32_t b = read_mem(cpu, cpu->edi, sz, &ok);
                    alu_sub(cpu, a, b, 0, sz);
                    cpu->esi += (uint32_t)step;
                    cpu->edi += (uint32_t)step;
                    cnt--;
                    if (rep_prefix == 0xF3 && !(cpu->eflags & EFLAGS_ZF)) break;
                    if (rep_prefix == 0xF2 && (cpu->eflags & EFLAGS_ZF)) break;
                }
                if (rep_prefix) cpu->ecx = cnt;
                break;
            }

            case 0xA8: case 0xA9: { /* TEST AL/eAX, imm */
                int sz = (op == 0xA8) ? 1 : op_size;
                uint32_t imm = fetch_imm(cpu, sz, &ok);
                alu_logic(cpu, read_reg(cpu, REG_EAX, sz) & imm, sz);
                break;
            }

            case 0xAA: case 0xAB: { /* STOS */
                int sz = (op == 0xAA) ? 1 : op_size;
                int32_t step = (cpu->eflags & EFLAGS_DF) ? -sz : sz;
                uint32_t val = read_reg(cpu, REG_EAX, sz);
                uint32_t cnt = rep_prefix ? cpu->ecx : 1u;
                while (cnt > 0 && ok) {
                    write_mem(cpu, cpu->edi, sz, val, &ok);
                    cpu->edi += (uint32_t)step;
                    cnt--;
                }
                if (rep_prefix) cpu->ecx = cnt;
                break;
            }

            case 0xAC: case 0xAD: { /* LODS */
                int sz = (op == 0xAC) ? 1 : op_size;
                int32_t step = (cpu->eflags & EFLAGS_DF) ? -sz : sz;
                uint32_t cnt = rep_prefix ? cpu->ecx : 1u;
                while (cnt > 0 && ok) {
                    uint32_t v = read_mem(cpu, cpu->esi, sz, &ok);
                    if (ok) write_reg(cpu, REG_EAX, sz, v);
                    cpu->esi += (uint32_t)step;
                    cnt--;
                }
                if (rep_prefix) cpu->ecx = cnt;
                break;
            }

            case 0xAE: case 0xAF: { /* SCAS */
                int sz = (op == 0xAE) ? 1 : op_size;
                int32_t step = (cpu->eflags & EFLAGS_DF) ? -sz : sz;
                uint32_t a = read_reg(cpu, REG_EAX, sz);
                uint32_t cnt = rep_prefix ? cpu->ecx : 1u;
                while (cnt > 0 && ok) {
                    uint32_t b = read_mem(cpu, cpu->edi, sz, &ok);
                    alu_sub(cpu, a, b, 0, sz);
                    cpu->edi += (uint32_t)step;
                    cnt--;
                    if (rep_prefix == 0xF3 && !(cpu->eflags & EFLAGS_ZF)) break;
                    if (rep_prefix == 0xF2 && (cpu->eflags & EFLAGS_ZF)) break;
                }
                if (rep_prefix) cpu->ecx = cnt;
                break;
            }

            case 0xC0: case 0xC1:
            case 0xD0: case 0xD1:
            case 0xD2: case 0xD3: { /* Shift/Rotate */
                int sz = (op & 1) ? op_size : 1;
                uint8_t modrm = fetch8(cpu, &ok);
                int sop = (modrm >> 3) & 7;
                modrm_rm_t rm = decode_modrm(cpu, modrm, seg_base, &ok);
                uint32_t val = read_rm(cpu, rm, sz, &ok);
                uint8_t cnt = (op < 0xD0) ? fetch8(cpu, &ok)
                            : (op < 0xD2) ? 1u
                                          : (uint8_t)(cpu->ecx & 0xFFu);
                uint32_t res = do_shift_op(cpu, sop, val, cnt, sz);
                if (ok) write_rm(cpu, rm, sz, res, &ok);
                break;
            }

            case 0xC2: { /* RET imm16 */
                uint16_t imm = fetch16(cpu, &ok);
                uint32_t ret_ip = pop_val(cpu, 4, &ok);
                cpu->esp += imm;
                if (ok) cpu->eip = ret_ip;
                break;
            }
            case 0xC3: { /* RET */
                uint32_t ret_ip = pop_val(cpu, 4, &ok);
                if (ok) cpu->eip = ret_ip;
                break;
            }

            case 0xC6: case 0xC7: { /* MOV rm, imm */
                int sz = (op == 0xC6) ? 1 : op_size;
                uint8_t modrm = fetch8(cpu, &ok);
                modrm_rm_t rm = decode_modrm(cpu, modrm, seg_base, &ok);
                uint32_t imm = fetch_imm(cpu, sz, &ok);
                if (ok) write_rm(cpu, rm, sz, imm, &ok);
                break;
            }

            case 0xC9: { /* LEAVE */
                cpu->esp = cpu->ebp;
                cpu->ebp = pop_val(cpu, 4, &ok);
                break;
            }

            case 0xCD: { /* INT imm8 */
                uint8_t vec = fetch8(cpu, &ok);
                if (!ok) goto fault;
                if (vec == 0x80) {
                    linux_syscall_dispatch(cpu);
                } else {
                    cpu->running = false;
                    cpu->exit_code = -128 - (int32_t)vec;
                }
                break;
            }

            case 0xE0: case 0xE1: case 0xE2: { /* LOOPNE/LOOPE/LOOP */
                int8_t rel = (int8_t)fetch8(cpu, &ok);
                cpu->ecx--;
                bool take = (cpu->ecx != 0);
                if (op == 0xE0) take = take && !(cpu->eflags & EFLAGS_ZF);
                if (op == 0xE1) take = take && (cpu->eflags & EFLAGS_ZF);
                if (take) cpu->eip += (uint32_t)(int32_t)rel;
                break;
            }
            case 0xE3: { /* JECXZ */
                int8_t rel = (int8_t)fetch8(cpu, &ok);
                if (cpu->ecx == 0) cpu->eip += (uint32_t)(int32_t)rel;
                break;
            }

            case 0xE8: { /* CALL rel32 */
                int32_t rel = (int32_t)fetch32(cpu, &ok);
                if (ok) push_val(cpu, 4, cpu->eip, &ok);
                if (ok) cpu->eip += (uint32_t)rel;
                break;
            }
            case 0xE9: { /* JMP rel32 */
                int32_t rel = (int32_t)fetch32(cpu, &ok);
                if (ok) cpu->eip += (uint32_t)rel;
                break;
            }
            case 0xEB: { /* JMP rel8 */
                int8_t rel = (int8_t)fetch8(cpu, &ok);
                if (ok) cpu->eip += (uint32_t)(int32_t)rel;
                break;
            }

            case 0xF6: case 0xF7: { /* Group 3: TEST, NOT, NEG, MUL, IMUL, DIV, IDIV */
                int sz = (op == 0xF6) ? 1 : op_size;
                uint8_t modrm = fetch8(cpu, &ok);
                int gop = (modrm >> 3) & 7;
                modrm_rm_t rm = decode_modrm(cpu, modrm, seg_base, &ok);
                uint32_t val = read_rm(cpu, rm, sz, &ok);
                switch (gop) {
                    case 0: case 1: { /* TEST rm, imm */
                        uint32_t imm = fetch_imm(cpu, sz, &ok);
                        alu_logic(cpu, val & imm, sz);
                        break;
                    }
                    case 2: /* NOT */
                        write_rm(cpu, rm, sz, ~val & mask_bits(sz), &ok);
                        break;
                    case 3: /* NEG */
                        write_rm(cpu, rm, sz, alu_sub(cpu, 0, val, 0, sz), &ok);
                        break;
                    case 4: { /* MUL */
                        uint64_t a = read_reg(cpu, REG_EAX, sz);
                        uint64_t p = a * (uint64_t)(val & mask_bits(sz));
                        write_reg(cpu, REG_EAX, sz, (uint32_t)p);
                        if (sz == 1) write_reg(cpu, REG_EAX, 2, (uint32_t)p);
                        else write_reg(cpu, REG_EDX, sz, (uint32_t)(p >> (sz * 8)));
                        break;
                    }
                    case 5: { /* IMUL */
                        int64_t a = sign_ext(read_reg(cpu, REG_EAX, sz), sz);
                        int64_t p = a * (int64_t)sign_ext(val, sz);
                        if (sz == 1) write_reg(cpu, REG_EAX, 2, (uint32_t)p);
                        else {
                            write_reg(cpu, REG_EAX, sz, (uint32_t)p);
                            write_reg(cpu, REG_EDX, sz, (uint32_t)((uint64_t)p >> (sz * 8)));
                        }
                        break;
                    }
                    case 6: { /* DIV */
                        uint32_t d = val & mask_bits(sz);
                        if (d == 0) goto fault;
                        uint64_t num = (sz == 1) ? read_reg(cpu, REG_EAX, 2)
                                     : (((uint64_t)read_reg(cpu, REG_EDX, sz) << (sz * 8)) | read_reg(cpu, REG_EAX, sz));
                        uint64_t q = num / d, r = num % d;
                        if (sz == 1) write_reg(cpu, REG_EAX, 2, (uint32_t)((q & 0xFF) | ((r & 0xFF) << 8)));
                        else { write_reg(cpu, REG_EAX, sz, (uint32_t)q); write_reg(cpu, REG_EDX, sz, (uint32_t)r); }
                        break;
                    }
                    case 7: { /* IDIV */
                        int32_t d = sign_ext(val, sz);
                        if (d == 0) goto fault;
                        int64_t num = (sz == 1) ? (int16_t)read_reg(cpu, REG_EAX, 2)
                                    : (int64_t)(((uint64_t)read_reg(cpu, REG_EDX, sz) << (sz * 8)) | read_reg(cpu, REG_EAX, sz));
                        if (sz == 2) num = (int32_t)num;
                        int64_t q = num / d, r = num % d;
                        if (sz == 1) write_reg(cpu, REG_EAX, 2, (uint32_t)((q & 0xFF) | ((r & 0xFF) << 8)));
                        else { write_reg(cpu, REG_EAX, sz, (uint32_t)q); write_reg(cpu, REG_EDX, sz, (uint32_t)r); }
                        break;
                    }
                }
                break;
            }

            case 0xFC: cpu->eflags &= ~EFLAGS_DF; break; /* CLD */
            case 0xFD: cpu->eflags |= EFLAGS_DF; break;  /* STD */

            case 0xFE:
            case 0xFF: { /* Group 4/5: INC, DEC, CALL, JMP, PUSH */
                int sz = (op == 0xFE) ? 1 : op_size;
                uint8_t modrm = fetch8(cpu, &ok);
                int gop = (modrm >> 3) & 7;
                modrm_rm_t rm = decode_modrm(cpu, modrm, seg_base, &ok);
                uint32_t v = read_rm(cpu, rm, sz, &ok);
                if (gop == 0 || gop == 1) {
                    uint32_t saved_cf = cpu->eflags & EFLAGS_CF;
                    uint32_t r = (gop == 0) ? alu_add(cpu, v, 1, 0, sz) : alu_sub(cpu, v, 1, 0, sz);
                    cpu->eflags = (cpu->eflags & ~EFLAGS_CF) | saved_cf;
                    write_rm(cpu, rm, sz, r, &ok);
                } else if (gop == 2) { /* CALL rm32 */
                    push_val(cpu, 4, cpu->eip, &ok);
                    if (ok) cpu->eip = v;
                } else if (gop == 4) { /* JMP rm32 */
                    cpu->eip = v;
                } else if (gop == 6) { /* PUSH rm32 */
                    push_val(cpu, sz, v, &ok);
                } else {
                    goto unimpl;
                }
                break;
            }

            case 0x0F: { /* Two-byte opcodes */
                uint8_t op2 = fetch8(cpu, &ok);
                if (!ok) goto fault;
                if (op2 >= 0x80 && op2 <= 0x8F) { /* Jcc rel32 */
                    int32_t rel = (int32_t)fetch32(cpu, &ok);
                    if (ok && eval_cc(cpu, op2)) cpu->eip += (uint32_t)rel;
                } else if (op2 >= 0x90 && op2 <= 0x9F) { /* SETcc rm8 */
                    uint8_t modrm = fetch8(cpu, &ok);
                    modrm_rm_t rm = decode_modrm(cpu, modrm, seg_base, &ok);
                    if (ok) write_rm(cpu, rm, 1, eval_cc(cpu, op2) ? 1u : 0u, &ok);
                } else if (op2 >= 0x40 && op2 <= 0x4F) { /* CMOVcc r, rm */
                    uint8_t modrm = fetch8(cpu, &ok);
                    int reg = (modrm >> 3) & 7;
                    modrm_rm_t rm = decode_modrm(cpu, modrm, seg_base, &ok);
                    uint32_t v = read_rm(cpu, rm, op_size, &ok);
                    if (ok && eval_cc(cpu, op2)) write_reg(cpu, reg, op_size, v);
                } else if (op2 == 0xB6 || op2 == 0xB7) { /* MOVZX */
                    int src_sz = (op2 == 0xB6) ? 1 : 2;
                    uint8_t modrm = fetch8(cpu, &ok);
                    int reg = (modrm >> 3) & 7;
                    modrm_rm_t rm = decode_modrm(cpu, modrm, seg_base, &ok);
                    uint32_t v = read_rm(cpu, rm, src_sz, &ok);
                    if (ok) write_reg(cpu, reg, op_size, v);
                } else if (op2 == 0xBE || op2 == 0xBF) { /* MOVSX */
                    int src_sz = (op2 == 0xBE) ? 1 : 2;
                    uint8_t modrm = fetch8(cpu, &ok);
                    int reg = (modrm >> 3) & 7;
                    modrm_rm_t rm = decode_modrm(cpu, modrm, seg_base, &ok);
                    uint32_t v = read_rm(cpu, rm, src_sz, &ok);
                    if (ok) write_reg(cpu, reg, op_size, (uint32_t)sign_ext(v, src_sz));
                } else if (op2 == 0xAF) { /* IMUL r, rm */
                    uint8_t modrm = fetch8(cpu, &ok);
                    int reg = (modrm >> 3) & 7;
                    modrm_rm_t rm = decode_modrm(cpu, modrm, seg_base, &ok);
                    uint32_t v = read_rm(cpu, rm, op_size, &ok);
                    int64_t p = (int64_t)sign_ext(read_reg(cpu, reg, op_size), op_size) *
                                (int64_t)sign_ext(v, op_size);
                    if (ok) write_reg(cpu, reg, op_size, (uint32_t)p);
                } else if (op2 == 0x1F) { /* Multi-byte NOP */
                    uint8_t modrm = fetch8(cpu, &ok);
                    decode_modrm(cpu, modrm, seg_base, &ok);
                } else {
                    goto unimpl;
                }
                break;
            }

            default:
            unimpl:
                printf("[cpu] Unimplemented opcode 0x%02x at EIP=0x%08x\n", op, start_eip);
                cpu->running = false;
                cpu->exit_code = -4; /* SIGILL */
                return -1;
        }

        if (!ok) {
        fault:
            printf("[cpu] Memory fault at EIP=0x%08x\n", start_eip);
            cpu->running = false;
            cpu->exit_code = -11; /* SIGSEGV */
            return -2;
        }
        cycles++;
        cpu->insn_count++;
    }
    return 0;
}

static void interp_invalidate(uint32_t vaddr, uint32_t len)
{
    (void)vaddr;
    (void)len;
}

const cpu_exec_backend_t cpu_interp_backend = {
    .name = "i386-interpreter",
    .init = interp_init,
    .run = interp_run,
    .invalidate_cache = interp_invalidate,
};
