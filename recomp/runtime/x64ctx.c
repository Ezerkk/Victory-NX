/* SPDX-License-Identifier: GPL-2.0-or-later
 * Runtime of the translated code. Adapted from tools/x64recomp/runtime/x64ctx.c of OlympusPort, by KaueSantosOFC. */
#include "x64ctx.h"
#ifdef __SWITCH__
#include <switch.h>
#else
#include <sched.h>
#endif

enum { MXCSR_DAZ = 1 << 6, MXCSR_FTZ = 1 << 15 };

#ifdef __aarch64__
static uint64_t get_fp(void) { uint64_t v; __asm__ volatile("mrs %0, fpcr" : "=r"(v)); return v; }
static void set_fp(uint64_t v) { __asm__ volatile("msr fpcr, %0\n\tisb" : : "r"(v)); }
/* FZ covers both directions. The rounding modes are the same four, with up and down swapped. */
static uint64_t host_mode(uint32_t mxcsr) {
    static const uint8_t rounding[] = {0, 2, 1, 3};
    return (uint64_t)rounding[mxcsr >> 13 & 3] << 22 | (uint64_t)((mxcsr & (MXCSR_DAZ | MXCSR_FTZ)) != 0) << 24;
}
#else
static uint64_t get_fp(void) { uint32_t v; __asm__ volatile("stmxcsr %0" : "=m"(v)); return v; }
static void set_fp(uint64_t mode) { uint32_t v = (uint32_t)mode; __asm__ volatile("ldmxcsr %0" : : "m"(v)); }
static uint64_t host_mode(uint32_t mxcsr) { return mxcsr; }
#endif

const char x64_order[] = /* how the program was compiled, for who writes what it did */
#ifdef X64_UNORDERED
    "nenhuma (só para medir)";
#elif defined(X64_LDAR)
    "cada leitura sozinha (só para medir)";
#else
    "como no x86";
#endif

void x64_enter(X64Ctx *ctx) { ctx->host_fp = get_fp(); set_fp(host_mode(ctx->mxcsr)); }
void x64_leave(X64Ctx *ctx) { set_fp(ctx->host_fp); }
void x64_set_mxcsr(X64Ctx *ctx, uint32_t mxcsr) { ctx->mxcsr = mxcsr; set_fp(host_mode(mxcsr)); }

uint64_t x64_get_rflags(const X64Ctx *ctx) {
    return 0x202 | ctx->cf | (uint64_t)ctx->pf << 2 | (uint64_t)ctx->zf << 6 | (uint64_t)ctx->sf << 7 |
           (uint64_t)ctx->df << 10 | (uint64_t)ctx->of << 11;
}

void x64_set_rflags(X64Ctx *ctx, uint64_t flags) {
    ctx->cf = flags & 1; ctx->pf = flags >> 2 & 1; ctx->zf = flags >> 6 & 1;
    ctx->sf = flags >> 7 & 1; ctx->df = flags >> 10 & 1; ctx->of = flags >> 11 & 1;
}

/* A program calls the same functions again and again by their addresses, and to look for one among tens of thousands took
 * 3% of the processor in the game. Here is where each one was, for all the threads and only of one program: the address in
 * the low half, and in the other one how far its code is from here. Both come in one load, and the table is left alone. */
static uint64_t recent[1 << 14];
static const X64Function *recent_of;

void x64_dispatch(X64Ctx *ctx, uint64_t address) {
    const uint64_t rva = address - ctx->image_base;
    uint64_t *const place = &recent[rva * 0x9e3779b97f4a7c15ull >> 50];
    const uint64_t before = __atomic_load_n(place, __ATOMIC_RELAXED);
    const X64Function *of = __atomic_load_n(&recent_of, __ATOMIC_RELAXED);
    if (before && (before & UINT32_MAX) == rva && of == ctx->functions) {
        ((X64Func)((uintptr_t)x64_dispatch + (uintptr_t)(intptr_t)(int32_t)(before >> 32)))(ctx);
        return;
    }
    size_t low = 0, high = ctx->function_count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        if (ctx->functions[middle].rva < rva) low = middle + 1;
        else high = middle;
    }
    if (low < ctx->function_count && ctx->functions[low].rva == rva) {
        const intptr_t far = (intptr_t)((uintptr_t)ctx->functions[low].run - (uintptr_t)x64_dispatch);
        if (!of) __atomic_compare_exchange_n(&recent_of, &of, ctx->functions, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED), of = __atomic_load_n(&recent_of, __ATOMIC_RELAXED);
        if (of == ctx->functions && rva <= UINT32_MAX && far == (int32_t)far) __atomic_store_n(place, (uint64_t)(uint32_t)far << 32 | rva, __ATOMIC_RELAXED);
        ctx->functions[low].run(ctx);
    } else x64_trap(ctx, address, "endereço que não é de uma função");
}

void x64_yield(void) {
#ifdef __SWITCH__
    svcSleepThread(YieldType_ToAnyThread);
#else
    sched_yield();
#endif
}

#ifdef X64_WATCH
#include <stdio.h>
void x64_watch(uint64_t at, const char *what, int saving, const char *name, uint64_t value, uint64_t truth) {
    fprintf(stderr, "registrador: em %#llx %s %s%s: tem %#llx, devia ter %#llx\n", (unsigned long long)at, what, name, saving ? " (guardando)" : "",
            (unsigned long long)value, (unsigned long long)truth);
}

void x64_watch_arguments(const X64Ctx *ctx, uint32_t number, const char *name) {
    static uint16_t told[4096]; /* one bit for each argument */
    if (number >= sizeof told / sizeof *told) return;
    const uint64_t have[] = {ctx->rdi, ctx->rsi, ctx->rdx, ctx->rcx, ctx->r8, ctx->r9, ctx->rax & 0xff, ctx->rsp},
                   want[] = {ctx->truth.rdi, ctx->truth.rsi, ctx->truth.rdx, ctx->truth.rcx, ctx->truth.r8, ctx->truth.r9, ctx->truth.rax & 0xff, ctx->truth.rsp};
    static const char *const names[] = {"rdi", "rsi", "rdx", "rcx", "r8", "r9", "al", "rsp"};
    const x64_half *vectors = &ctx->truth.v0;
    for (int i = 0; i < 16; ++i) {
        if (told[number] >> i & 1 || (i < 8 ? have[i] == want[i] : ctx->vec[i - 8].half[0].u64[0] == vectors[i - 8][0])) continue;
        told[number] |= (uint16_t)(1 << i);
        if (i < 8) fprintf(stderr, "argumento de %s: %s tem %#llx, devia ter %#llx\n", name, names[i], (unsigned long long)have[i], (unsigned long long)want[i]);
        else fprintf(stderr, "argumento de %s: v%d\n", name, i - 8);
    }
}
#endif
