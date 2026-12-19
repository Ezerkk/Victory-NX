/* SPDX-License-Identifier: GPL-2.0-or-later
 * The x87 unit: eight registers of 80 bits, in a stack. The PS4's C library uses it for long double.
 * Only with integers, since ARM has no such format: the results, down to the last bit, and the status word are the
 * CPU's. Exceptions only leave their bits in the status word: none interrupts the program, even when it asks for that.
 * Using a register that is empty, or filling one that is not, is not noticed. */
#ifndef VICTORY_X64FPU_H
#define VICTORY_X64FPU_H

static inline X64F80 x64_st(const X64Ctx *ctx, int i) { return ctx->fpu.st[(ctx->fpu.top + i) & 7]; }
static inline void x64_fpu_set(X64Ctx *ctx, int i, X64F80 value) {
    const int at = (ctx->fpu.top + i) & 7;
    ctx->fpu.st[at] = value;
    ctx->fpu.used |= (uint8_t)(1 << at);
}
static inline void x64_fpu_free(X64Ctx *ctx, int i) { ctx->fpu.used &= (uint8_t)~(1 << ((ctx->fpu.top + i) & 7)); }
static inline void x64_fpu_turn(X64Ctx *ctx, int by) { /* FINCSTP, FDECSTP */
    ctx->fpu.top = (ctx->fpu.top + by) & 7;
    ctx->fpu.status &= (uint16_t)~X64_FPU_C1;
}
static inline void x64_fpu_move(X64Ctx *ctx, int i) { x64_fpu_set(ctx, i, x64_st(ctx, 0)); x64_fpu_turn(ctx, 0); }
static inline void x64_fpu_move_from(X64Ctx *ctx, int i) { x64_fpu_set(ctx, 0, x64_st(ctx, i)); }
static inline void x64_fpu_pop(X64Ctx *ctx) { x64_fpu_free(ctx, 0); ctx->fpu.top = (ctx->fpu.top + 1) & 7; }
static inline void x64_fpu_push(X64Ctx *ctx, X64F80 value) { x64_fpu_turn(ctx, -1); x64_fpu_set(ctx, 0, value); }

/* From memory, exactly: to a new register, or for an operation with ST(0) */
void x64_fpu_load32(X64Ctx *ctx, uint32_t bits);
void x64_fpu_load64(X64Ctx *ctx, uint64_t bits);
X64F80 x64_fpu_operand32(X64Ctx *ctx, uint32_t bits);
X64F80 x64_fpu_operand64(X64Ctx *ctx, uint64_t bits);
X64F80 x64_f80_integer(int64_t value);
/* The 10 bytes as they are, in one copy: tests/recomp/order_watch.c counts accesses */
static inline void x64_fpu_load80(X64Ctx *ctx, uint64_t address) {
    x64_fpu_push(ctx, (X64F80){0, 0});
    memcpy(&ctx->fpu.st[ctx->fpu.top & 7], (const void *)(uintptr_t)address, 10);
}
static inline void x64_fpu_store80(X64Ctx *ctx, uint64_t address) {
    memcpy((void *)(uintptr_t)address, &ctx->fpu.st[ctx->fpu.top & 7], 10);
    x64_fpu_turn(ctx, 0);
}
static inline X64F80 x64_f80(uint64_t mantissa, uint16_t exponent) { return (X64F80){mantissa, exponent}; }

/* To memory, with the rounding mode. `truncate`: FISTTP */
uint32_t x64_fpu_to32(X64Ctx *ctx, X64F80 value);
uint64_t x64_fpu_to64(X64Ctx *ctx, X64F80 value);
uint64_t x64_fpu_to_integer(X64Ctx *ctx, X64F80 value, int bits, int truncate);

X64F80 x64_fpu_arith(X64Ctx *ctx, char op, X64F80 a, X64F80 b); /* + - * / */
enum { X64_FPU_LESS = X64_FPU_C0, X64_FPU_EQUAL = X64_FPU_C3, X64_FPU_UNORDERED = X64_FPU_C0 | X64_FPU_C2 | X64_FPU_C3 };
unsigned x64_fpu_compare(X64Ctx *ctx, X64F80 a, X64F80 b, int quiet); /* one of these, or 0 */
void x64_fpu_condition(X64Ctx *ctx, unsigned codes);                  /* C0, C2 and C3 */
void x64_fpu_examine(X64Ctx *ctx);                                    /* FXAM */
void x64_fpu_sign(X64Ctx *ctx, int keep, int flip);                   /* FABS, FCHS */
void x64_fpu_constant(X64Ctx *ctx, int which);                        /* 0xe8 to 0xee: the second byte of FLD1 to FLDZ */
void x64_fpu_square_root(X64Ctx *ctx);
void x64_fpu_round(X64Ctx *ctx);
void x64_fpu_scale(X64Ctx *ctx);
void x64_fpu_extract(X64Ctx *ctx);
void x64_fpu_remainder(X64Ctx *ctx, int nearest); /* FPREM, FPREM1: all at once, so C2 never asks for another */

void x64_fpu_reset(X64Ctx *ctx);                  /* FNINIT */
uint16_t x64_fpu_status(const X64Ctx *ctx);
void x64_fpu_store_environment(X64Ctx *ctx, uint64_t address); /* 28 bytes; the address of the last instruction is 0 */
void x64_fpu_load_environment(X64Ctx *ctx, uint64_t address);
#endif
