/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "runner.h"
#include "x64image.h"
#include "fpu_values.h"
#include "image.inc"

#define PROGRAM(name) {#name, RVA_##name},
const ProgramTest programs[] = {
#include "programs.inc"
};
const int program_count = sizeof programs / sizeof *programs;
const uint64_t recomp_order_send = RVA_order_send, recomp_order_receive = RVA_order_receive,
               recomp_order_send_data = RVA_order_send_data, recomp_order_receive_data = RVA_order_receive_data;
_Alignas(64) uint8_t recomp_memory[MEMORY_SIZE];

static uint64_t state;
static uint64_t next(void) { /* xorshift64*: the same numbers everywhere */
    state ^= state >> 12; state ^= state << 25; state ^= state >> 27;
    return state * 0x2545f4914f6cdd1dull;
}
static void seed(uint64_t value) { state = value * 0x9e3779b97f4a7c15ull + 1; next(); next(); }

static uint64_t random_integer(void) {
    static const uint64_t edges[] = {0, 1, ~0ull, 0x7f, 0x80, 0xff, 0x7fff, 0x8000, 0xffff, 0x7fffffff, 0x80000000, 0xffffffff,
                                     0x7fffffffffffffff, 0x8000000000000000, 0xffffffff80000000, 0x100000000};
    const uint64_t value = next(), kind = value >> 61;
    if (kind < 3) return next();
    if (kind < 4) return next() >> (value & 63);
    return edges[value & 15];
}

static uint32_t random_float(void) {
    static const uint32_t special[] = {0x00000000, 0x80000000, 0x3f800000, 0xbfc00000, 0x3f000000, 0x40200000, /* 0 -0 1 -1.5 0.5 2.5 */
        0x4f000000, 0xcf000000, 0x4effffff, 0xcf000001, 0x5f000000, 0xdf000000, /* the limits of int32 and int64 */
        0x7fc00000, 0x7fa00001, 0xffc12345, 0x7f800000, 0xff800000,             /* NaN (one signaling) and infinity */
        0x00000001, 0x807fffff, 0x00800000, 0x7f7fffff};                        /* denormals, smallest and largest */
    const uint64_t value = next();
    if (value >> 62 == 0) return special[value % (sizeof special / sizeof *special)];
    const float number = (float)((int64_t)(value & 0xffffff) - 0x800000) / (float)(1 << (value >> 32 & 31));
    uint32_t bits;
    memcpy(&bits, &number, 4);
    return bits;
}

static uint64_t random_double(void) {
    static const uint64_t special[] = {0, 0x8000000000000000, 0x3ff0000000000000, 0xbff8000000000000, 0x3fe0000000000000, 0x4004000000000000,
        0x41e0000000000000, 0xc1e0000000000000, 0x41dfffffffc00000, 0xc1e0000000200000, 0x41dfffffffe00000, 0x43e0000000000000,
        0xc3e0000000000000, 0xc3e0000000000001, 0x7ff8000000000000, 0x7ff4000000000001, 0xfff8000012345678, 0x7ff0000000000000,
        0xfff0000000000000, 1, 0x800fffffffffffff, 0x0010000000000000, 0x7fefffffffffffff, 0x47efffffe0000000, 0x3690000000000000,
        0x380fffffc0000000};
    const uint64_t value = next();
    if (value >> 62 == 0) return special[value % (sizeof special / sizeof *special)];
    const double number = (double)((int64_t)(value & 0xffffffffffff) - 0x800000000000) / (double)(1ull << (value >> 48 & 63));
    uint64_t bits;
    memcpy(&bits, &number, 8);
    return bits;
}

/* Vectors and memory, by round: floats, doubles, anything, integers at the limits */
static void fill(void *target, int size, int round) {
    for (int i = 0; i < size; i += 8) {
        uint64_t value;
        switch (round & 3) {
        case 0: value = random_float(); value |= (uint64_t)random_float() << 32; break;
        case 1: value = random_double(); break;
        case 2: value = next(); break;
        default: value = random_integer();
        }
        memcpy((uint8_t *)target + i, &value, 8);
    }
}

static void prepare_division(const Case *test, X64Ctx *ctx) {
    const int width = test->argument & 0x7f, is_signed = test->prepare == PREPARE_DIVIDE_SIGNED;
    const uint64_t mask = ~0ull >> (64 - width);
    uint64_t divisor = random_integer() & mask, quotient = random_integer() & mask, rest;
    if (divisor == 0) divisor = 3;
    unsigned __int128 dividend;
    if (is_signed) { /* a quotient in range, then the dividend from it */
        const int shift = 64 - width;
        const int64_t d = (int64_t)(divisor << shift) >> shift, q = (int64_t)(quotient << shift) >> shift;
        const uint64_t size = d < 0 ? -(uint64_t)d : (uint64_t)d;
        rest = next() % size;
        const int negative = q == 0 ? (int)(next() & 1) : (q < 0) != (d < 0); /* the rest has the sign of the dividend */
        dividend = (unsigned __int128)((__int128)q * d + (negative ? -(__int128)rest : (__int128)rest));
    } else {
        rest = next() % divisor;
        dividend = (unsigned __int128)quotient * divisor + rest;
    }
    const uint64_t low = (uint64_t)dividend & mask, high = (uint64_t)(dividend >> width) & mask;
    if (width == 8) ctx->rax = (ctx->rax & ~0xffffull) | low | high << 8;
    else { ctx->rax = (ctx->rax & ~mask) | low; ctx->rdx = (ctx->rdx & ~mask) | high; }
    if (test->argument & 0x80) {
        uint64_t address = 0;
        for (int i = 0; i < 16; ++i) if (test->pointers >> i & 1) address = ctx->gpr[i];
        memcpy((void *)(uintptr_t)(address + (uint64_t)(int64_t)test->displacement), &divisor, (size_t)width / 8);
    } else {
        uint64_t *where = &ctx->gpr[test->displacement & 15];
        const int shift = test->displacement & 0x100 ? 8 : 0;
        *where = (*where & ~(mask << shift)) | divisor << shift;
    }
}

/* Numbers that fit the instruction: for the ones that read memory, what is there too */
static void prepare_fpu(const Case *test, X64Ctx *ctx) {
    ctx->fpu.control = random_control(next);
    ctx->fpu.top = next() & 7;
    ctx->fpu.status = next() & 0x4700;
    for (int i = 0; i < 8; ++i) x64_fpu_set(ctx, i, random_f80(next));
    if (test->prepare == PREPARE_REMAINDER) { /* near enough: the CPU would need to repeat the instruction */
        X64F80 *divisor = &ctx->fpu.st[(ctx->fpu.top + 1) & 7];
        const int exponent = (x64_st(ctx, 0).e & 0x7fff) - (int)(next() % 64) + 1;
        if (divisor->m && exponent > 0) *divisor = (X64F80){divisor->m | 1ull << 63, (uint16_t)exponent};
        else *divisor = (X64F80){~0ull, 0x7ffe};
    }
    for (int i = 0; i < test->fpu - 1; ++i) { x64_fpu_set(ctx, 7 - i, (X64F80){0, 0}); x64_fpu_free(ctx, 7 - i); }
}

void recomp_prepare(const Case *test, int number, int round, X64Ctx *ctx) {
    seed((uint64_t)number * 64 + (uint64_t)round);
    memset(ctx, 0, sizeof *ctx);
    const uint64_t middle = (uint64_t)(uintptr_t)recomp_memory + MEMORY_MIDDLE;
    for (int i = 0; i < 16; ++i) {
        ctx->gpr[i] = random_integer();
        if (test->small >> i & 1) ctx->gpr[i] = test->prepare == PREPARE_ALIGNED ? (next() % 4 - 2) * test->argument : next() % 32 - 16;
        if (test->pointers >> i & 1) ctx->gpr[i] = middle + next() % 4 * 64 - 128;
    }
    ctx->rsp = middle;
    fill(ctx->vec, sizeof ctx->vec, round);
    fill(recomp_memory, MEMORY_SIZE, round);
    if (round % 8 == 7) { /* equal values are rare by chance, and compare-and-exchange needs them */
        memset(recomp_memory, 0, MEMORY_SIZE);
        for (int i = 0; i < 16; ++i) if (i != 4 && !((test->pointers | test->small) >> i & 1)) ctx->gpr[i] = next() >> 60 == 0;
    }
    const uint64_t flags = next();
    ctx->cf = flags & 1; ctx->pf = flags >> 1 & 1; ctx->zf = flags >> 2 & 1; ctx->sf = flags >> 3 & 1; ctx->of = flags >> 4 & 1;
    ctx->df = (test->pointers & 0xc0) == 0xc0 && (flags >> 5 & 1);
    ctx->mxcsr = X64_MXCSR_PS4;
    if (test->prepare == PREPARE_COUNT) ctx->rcx = (ctx->rcx & ~0xffull) | (next() % (test->argument + 1u) + next() % 7 * 32);
    if (test->prepare == PREPARE_REPEAT) ctx->rcx = next() % 20;
    if (test->prepare == PREPARE_DIVIDE || test->prepare == PREPARE_DIVIDE_SIGNED) prepare_division(test, ctx);
    if (test->fpu) prepare_fpu(test, ctx);
}

uint64_t recomp_vector(uint64_t lane, int compare) {
    if (compare == EXACT) return lane;
    if (compare == ANY_NAN64) return (lane & 0x7ff0000000000000) == 0x7ff0000000000000 && lane << 12 ? 0x7ff8000000000000 : lane;
    for (int shift = 0; shift < 64; shift += 32) {
        const uint32_t half = (uint32_t)(lane >> shift);
        if ((half & 0x7f800000) == 0x7f800000 && half << 9) lane = (lane & ~(0xffffffffull << shift)) | 0x7fc00000ull << shift;
    }
    return lane;
}

static uint64_t mix(uint64_t hash, uint64_t value) {
    hash = (hash ^ value) * 0x9fb21c651e98df25ull;
    return hash ^ hash >> 32;
}

uint32_t recomp_hash(const Case *test, const X64Ctx *ctx) {
    uint64_t hash = 1;
    const uint64_t base = (uint64_t)(uintptr_t)recomp_memory;
    for (int i = 0; i < 16; ++i) hash = mix(hash, ctx->gpr[i] - (i == 4 || (test->pointers_out >> i & 1) ? base : 0));
    if (test->compare != APPROXIMATE)
        for (int i = 0; i < 16; ++i) for (int k = 0; k < 4; ++k) hash = mix(hash, recomp_vector(ctx->vec[i].u64[k], test->compare));
    hash = mix(hash, x64_get_rflags(ctx) & test->flags);
    if (test->fpu) {
        hash = mix(hash, (uint64_t)ctx->fpu.used << 32 | (uint64_t)ctx->fpu.control << 16 | x64_fpu_status(ctx));
        for (int i = 0; i < 8; ++i) if (ctx->fpu.used >> i & 1) hash = mix(mix(hash, ctx->fpu.st[i].m), ctx->fpu.st[i].e);
    }
    for (int i = 0; i < MEMORY_SIZE; i += 8) hash = mix(hash, recomp_vector(X64_M64(recomp_memory + i), test->compare));
    return (uint32_t)hash;
}

/* Programs */

static const uint8_t image_bytes[] = {
#embed "programs/image.bin"
};
extern const X64Image x64_image;

size_t recomp_image_size(void) { return sizeof image_bytes; }
void recomp_load(uint8_t *image) { x64_image_load(&x64_image, image, image_bytes, NULL, NULL); }

uint64_t recomp_seed(int round) { seed((uint64_t)round); return next(); }

uint64_t recomp_output_hash(uint64_t result, const uint8_t *output) {
    uint64_t hash = mix(1, result);
    for (int i = 0; i < PROGRAM_OUTPUT; i += 8) hash = mix(hash, X64_M64(output + i));
    return hash;
}

int recomp_call(uint8_t *image, const X64Function *functions, uint64_t rva, uint8_t *stack, void *first, uint64_t second, uint64_t *result) {
    X64Ctx ctx;
    memset(&ctx, 0, sizeof ctx);
    ctx.mxcsr = X64_MXCSR_PS4;
    x64_fpu_reset(&ctx);
    ctx.image_base = (uint64_t)(uintptr_t)image;
    ctx.functions = functions;
    ctx.function_count = x64_function_count;
    ctx.rsp = (uint64_t)(uintptr_t)stack + STACK_SIZE - 72; /* aligned to 16 before the return address */
    ctx.rdi = (uint64_t)(uintptr_t)first;
    ctx.rsi = second;
    for (int i = 12; i < 16; ++i) ctx.gpr[i] = (uint64_t)i * 0x123456789;
    const X64Ctx before = ctx;
    x64_enter(&ctx);
    x64_dispatch(&ctx, ctx.image_base + rva);
    x64_leave(&ctx);
    /* What every function must give back as it was */
    *result = ctx.rax;
    return ctx.rsp == before.rsp + 8 && ctx.rbx == before.rbx && ctx.rbp == before.rbp && ctx.r12 == before.r12 &&
           ctx.r13 == before.r13 && ctx.r14 == before.r14 && ctx.r15 == before.r15;
}

uint64_t recomp_run_program(uint8_t *image, int number, int round, uint8_t *output) {
    static _Alignas(64) uint8_t stack[STACK_SIZE];
    uint64_t result;
    memset(output, 0, PROGRAM_OUTPUT);
    return recomp_call(image, x64_functions, programs[number].rva, stack, output, recomp_seed(round), &result) ?
        recomp_output_hash(result, output) : 0;
}
