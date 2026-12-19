/* SPDX-License-Identifier: GPL-2.0-or-later
 * PC only: recomp/runtime/x64fpu.c against the CPU, with millions of numbers. The translation of each instruction is
 * compared with the others, in cases.c; here only the calculations. */
#include "fpu_values.h"
#include <stdio.h>
#include <stdlib.h>

void x64_trap(X64Ctx *ctx, uint64_t address, const char *what) { (void)ctx; (void)address; (void)what; }

static uint64_t state = 0x123456789abcdef;
static uint64_t next(void) {
    state ^= state >> 12; state ^= state << 25; state ^= state >> 27;
    return state * 0x2545f4914f6cdd1dull;
}

typedef struct __attribute__((packed)) { uint32_t control, status, tags, other[4]; struct __attribute__((packed)) { uint64_t m; uint16_t e; } st[8]; } Saved;
_Static_assert(sizeof(Saved) == 108, "FNSAVE");
typedef struct { _Alignas(16) uint8_t bytes[32]; } Memory;

/* ST(0) and ST(1) are numbers, and each operation may read and write `m` */
#define OPERATIONS(op) \
    op(add, "faddp", a = x64_st(c, 1); x64_fpu_set(c, 1, x64_fpu_arith(c, '+', a, x64_st(c, 0))); x64_fpu_pop(c)) \
    op(subtract, "fsub %%st(1), %%st", x64_fpu_set(c, 0, x64_fpu_arith(c, '-', x64_st(c, 0), x64_st(c, 1)))) \
    op(multiply, "fmul %%st(1), %%st", x64_fpu_set(c, 0, x64_fpu_arith(c, '*', x64_st(c, 0), x64_st(c, 1)))) \
    op(divide, "fdiv %%st(1), %%st", x64_fpu_set(c, 0, x64_fpu_arith(c, '/', x64_st(c, 0), x64_st(c, 1)))) \
    op(add_32, "fadds (%1)", x64_fpu_set(c, 0, x64_fpu_arith(c, '+', x64_st(c, 0), x64_fpu_operand32(c, X64_M32(m))))) \
    op(multiply_64, "fmull (%1)", x64_fpu_set(c, 0, x64_fpu_arith(c, '*', x64_st(c, 0), x64_fpu_operand64(c, X64_M64(m))))) \
    op(divide_integer, "fidivl (%1)", x64_fpu_set(c, 0, x64_fpu_arith(c, '/', x64_st(c, 0), x64_f80_integer((int32_t)X64_M32(m))))) \
    op(load_32, "ffree %%st(7)\nflds (%1)", x64_fpu_load32(c, X64_M32(m))) \
    op(load_64, "ffree %%st(7)\nfldl (%1)", x64_fpu_load64(c, X64_M64(m))) \
    op(load_integer, "ffree %%st(7)\nfildll (%1)", x64_fpu_push(c, x64_f80_integer((int64_t)X64_M64(m)))) \
    op(store_32, "fsts (%1)", X64_M32(m) = x64_fpu_to32(c, x64_st(c, 0))) \
    op(store_64, "fstl (%1)", X64_M64(m) = x64_fpu_to64(c, x64_st(c, 0))) \
    op(integer_16, "fists (%1)", X64_M16(m) = (uint16_t)x64_fpu_to_integer(c, x64_st(c, 0), 16, 0)) \
    op(integer_32, "fistl (%1)", X64_M32(m) = (uint32_t)x64_fpu_to_integer(c, x64_st(c, 0), 32, 0)) \
    op(integer_64, "fistpll (%1)", X64_M64(m) = x64_fpu_to_integer(c, x64_st(c, 0), 64, 0); x64_fpu_pop(c)) \
    op(truncate_16, "fisttps (%1)", X64_M16(m) = (uint16_t)x64_fpu_to_integer(c, x64_st(c, 0), 16, 1); x64_fpu_pop(c)) \
    op(truncate_32, "fisttpl (%1)", X64_M32(m) = (uint32_t)x64_fpu_to_integer(c, x64_st(c, 0), 32, 1); x64_fpu_pop(c)) \
    op(truncate_64, "fisttpll (%1)", X64_M64(m) = x64_fpu_to_integer(c, x64_st(c, 0), 64, 1); x64_fpu_pop(c)) \
    op(square_root, "fsqrt", x64_fpu_square_root(c)) \
    op(compare, "fcom %%st(1)", x64_fpu_condition(c, x64_fpu_compare(c, x64_st(c, 0), x64_st(c, 1), 0))) \
    op(compare_quiet, "fucom %%st(1)", x64_fpu_condition(c, x64_fpu_compare(c, x64_st(c, 0), x64_st(c, 1), 1))) \
    op(examine, "fxam", x64_fpu_examine(c)) \
    op(round, "frndint", x64_fpu_round(c)) \
    op(scale, "fscale", x64_fpu_scale(c)) \
    op(extract, "ffree %%st(7)\nfxtract", x64_fpu_extract(c)) \
    op(remainder, "1: fprem\nfnstsw %%ax\ntest $4, %%ah\njnz 1b", x64_fpu_remainder(c, 0)) \
    op(remainder_nearest, "1: fprem1\nfnstsw %%ax\ntest $4, %%ah\njnz 1b", x64_fpu_remainder(c, 1)) \
    op(absolute, "fabs", x64_fpu_sign(c, 0, 0)) \
    op(negate, "fchs", x64_fpu_sign(c, 1, 1)) \
    op(constants, "ffree %%st(7)\nffree %%st(6)\nffree %%st(5)\nffree %%st(4)\nffree %%st(3)\nffree %%st(2)\nfldl2t\nfldl2e\nfldpi\nfldlg2\nfldln2\nfld1", \
       for (int i = 1; i < 6; ++i) x64_fpu_constant(c, 0xe8 + i); x64_fpu_constant(c, 0xe8)) \
    op(environment, "fnstenv (%1)\nmovl $0, 4(%1)\nfldenv (%1)\nmovq $0, 12(%1)\nmovl $0, 20(%1)", \
       x64_fpu_store_environment(c, (uint64_t)(uintptr_t)m); X64_M32(m + 4) = 0; x64_fpu_load_environment(c, (uint64_t)(uintptr_t)m))
#define NATIVE(name, code, ...) static void cpu_##name(Saved *s, uint8_t *m) { \
    __asm__ volatile("frstor (%0)\n" code "\nfnsave (%0)" : : "r"(s), "r"(m) : "memory", "cc", "rax"); }
#define OURS(name, code, ...) static void our_##name(X64Ctx *c, uint8_t *m) { X64F80 a = {0, 0}; (void)a; (void)m; __VA_ARGS__; }
#define ROW(name, code, ...) {#name, cpu_##name, our_##name},
OPERATIONS(NATIVE)
OPERATIONS(OURS)
static const struct { const char *name; void (*cpu)(Saved *, uint8_t *); void (*our)(X64Ctx *, uint8_t *); } operations[] = {OPERATIONS(ROW)};

static uint64_t operand(X64F80 a) { /* for memory: a number near those of the registers, as a float, a double or an integer */
    const uint64_t v = next();
    const double d = (double)(int64_t)a.m;
    const float f = (float)(int32_t)(a.m >> 32);
    uint64_t bits = 0;
    switch (v & 7) {
    case 0: memcpy(&bits, &f, 4); return bits;
    case 1: memcpy(&bits, &d, 8); return bits;
    case 2: return v >> 4 & 1 ? 0x7ff0000000000001 | (v & 0x8000000000000) : 0x7f800001 | (v >> 8 & 0x80400000); /* NaN */
    case 3: return (v >> 32 & 0x807fffff) | (v >> 5 & 1 ? 0 : 0x7f800000);
    case 4: return v & 0x800fffffffffffff;
    case 5: return (uint64_t)((int64_t)(v >> 8 & 15) - 8);
    default: return next();
    }
}

int main(int count, char **arguments) { /* how many numbers, and the first one, for a longer run */
    const int ROUNDS = count > 1 ? atoi(arguments[1]) : 150000;
    if (count > 2) state += (uint64_t)atoll(arguments[2]);
    int bad = 0;
    for (size_t i = 0; i < sizeof operations / sizeof *operations; ++i) {
        int wrong = 0;
        for (int round = 0; round < ROUNDS; ++round) {
            static X64Ctx ctx;
            static Saved saved;
            static Memory cpu_memory, our_memory;
            memset(&saved, 0, sizeof saved);
            saved.control = random_control(next);
            const int top = next() & 7;
            saved.status = (uint32_t)(top << 11 | (next() & 0x4700));
            ctx.fpu.control = (uint16_t)saved.control;
            ctx.fpu.status = saved.status & 0x4700;
            ctx.fpu.top = (uint8_t)top;
            ctx.fpu.used = 0xff;
            X64F80 value[2] = {random_f80(next), random_f80(next)};
            if (next() % 4 == 0) value[1].e = (uint16_t)((value[1].e & 0x8000) | ((value[0].e + next() % 5 - 2) & 0x7fff));
            if (next() % 32 == 0) value[1].m = value[0].m;
            if (next() % 4 == 0 && i >= 23) value[1].e = (uint16_t)(0x3ffe + next() % 16) | (value[1].e & 0x8000); /* a scale in range */
            for (int k = 0; k < 8; ++k) {
                const X64F80 v = k < 2 ? value[k] : (X64F80){1ull << 63, (uint16_t)(0x3fff + k)};
                saved.st[k].m = v.m; saved.st[k].e = v.e;
                x64_fpu_set(&ctx, k, v);
            }
            memset(&cpu_memory, 0, sizeof cpu_memory);
            const uint64_t bits = operand(value[1]);
            memcpy(cpu_memory.bytes, &bits, 8);
            our_memory = cpu_memory;
            operations[i].cpu(&saved, cpu_memory.bytes);
            operations[i].our(&ctx, our_memory.bytes);
            /* The CPU takes several steps when the exponents are far apart, and what is left of one may be a denormal for the next */
            const int steps = !strncmp(operations[i].name, "remainder", 9) && (value[0].e & 0x7fff) - (value[1].e & 0x7fff) >= 64;
            const uint32_t status = steps ? 0x7f3d : 0x7f3f;
            int differs = memcmp(&cpu_memory, &our_memory, sizeof our_memory) != 0 ||
                          (saved.status & status) != (x64_fpu_status(&ctx) & status) || (saved.control & 0x1f3f) != (ctx.fpu.control & 0x1f3f);
            for (int k = 0; k < 8; ++k) {
                const int used = ctx.fpu.used >> ((ctx.fpu.top + k) & 7) & 1;
                const X64F80 v = x64_st(&ctx, k);
                differs |= used != ((saved.tags >> (2 * ((ctx.fpu.top + k) & 7)) & 3) != 3);
                differs |= used && (v.m != saved.st[k].m || v.e != saved.st[k].e);
            }
            if (differs && wrong++ < 4) {
                const X64F80 v = x64_st(&ctx, 0);
                printf("x87 %s: controle %04x, %04x:%016llx e %04x:%016llx, memoria %016llx\n  CPU %04x:%016llx %04x %016llx, aqui %04x:%016llx %04x %016llx\n",
                       operations[i].name, (unsigned)saved.control & 0xffff, value[0].e, (unsigned long long)value[0].m, value[1].e,
                       (unsigned long long)value[1].m, (unsigned long long)bits, saved.st[0].e, (unsigned long long)saved.st[0].m,
                       (unsigned)saved.status & 0xffff, (unsigned long long)X64_M64(cpu_memory.bytes), v.e, (unsigned long long)v.m,
                       x64_fpu_status(&ctx), (unsigned long long)X64_M64(our_memory.bytes));
            }
        }
        if (wrong) printf("x87 %s: %d de %d diferentes\n", operations[i].name, wrong, ROUNDS);
        bad += wrong != 0;
    }
    if (!bad) printf("x87: %d operacoes iguais a CPU, %d contas cada\n", (int)(sizeof operations / sizeof *operations), ROUNDS);
    return bad != 0;
}
