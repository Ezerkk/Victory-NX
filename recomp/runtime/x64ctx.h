/* SPDX-License-Identifier: GPL-2.0-or-later
 * The x86-64 machine as the translated code sees it: registers, flags, memory and calls by address.
 * Adapted from switch/include/x64ctx.h of OlympusPort, by KaueSantosOFC.
 *
 * A translated function keeps the registers it uses in variables with their names (rax, v0, cf...) and has them here
 * only when it calls or returns (recomp/registers.py).
 *
 * Guest addresses are host addresses. Translated code must be built with -ffp-contract=off (a fused multiply-add
 * rounds once, x86 rounds twice), -fno-math-errno and -fwrapv, and run between x64_enter and x64_leave. */
#ifndef VICTORY_X64CTX_H
#define VICTORY_X64CTX_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* Half of a vector register, as real vectors: C compilers do not keep unions of arrays in the CPU's registers */
#define X64_LANES(type) type __attribute__((vector_size(16)))
typedef X64_LANES(uint64_t) x64_half;
typedef union {
    X64_LANES(uint8_t) u8;   X64_LANES(int8_t) s8;
    X64_LANES(uint16_t) u16; X64_LANES(int16_t) s16;
    X64_LANES(uint32_t) u32; X64_LANES(int32_t) s32;
    X64_LANES(uint64_t) u64; X64_LANES(int64_t) s64;
    X64_LANES(float) f32;
    X64_LANES(double) f64;
    x64_half v;
} X64Half;

typedef union {
    X64Half half[2];
    uint8_t u8[32];   int8_t s8[32];
    uint16_t u16[16]; int16_t s16[16];
    uint32_t u32[8];  int32_t s32[8];
    uint64_t u64[4];  int64_t s64[4];
    float f32[8];
    double f64[4];
} X64Vec;

/* The x87 unit (x64fpu.h). The status is kept without the top of the stack, and the registers are in their own order. */
typedef struct { uint64_t m; uint16_t e; } X64F80; /* mantissa; sign and exponent */
typedef struct { X64F80 st[8]; uint16_t control, status; uint8_t top, used; } X64Fpu;
enum { X64_FPU_C0 = 0x100, X64_FPU_C1 = 0x200, X64_FPU_C2 = 0x400, X64_FPU_C3 = 0x4000 };
enum { X64_FPU_CONTROL_PS4 = 0x37f }; /* for every new thread, as MXCSR: all 64 bits of mantissa, to the nearest */

typedef struct X64Ctx X64Ctx;
typedef void (*X64Func)(X64Ctx *ctx);
typedef struct { uint64_t rva; X64Func run; const void *code; } X64Function; /* code: the one that `run` calls (recomp/calls.py) */

struct X64Ctx {
    union {
        struct { uint64_t rax, rcx, rdx, rbx, rsp, rbp, rsi, rdi, r8, r9, r10, r11, r12, r13, r14, r15; };
        uint64_t gpr[16];
    };
    uint8_t cf, pf, zf, sf, of, df; /* AF only serves decimal arithmetic, which 64-bit code does not have */
    uint32_t mxcsr;
    X64Vec vec[16];
    uint64_t fs_base, gs_base;
    uint64_t image_base;            /* where the translated image is; code addresses are image_base + rva */
    const X64Function *functions;   /* sorted by rva */
    size_t function_count;
    X64Fpu fpu;
    uint64_t host_fp;               /* the host's floating point mode, kept by x64_enter */
    uint32_t recent[16], recent_count; /* the last imports called (x64_call_import), to say where a program stopped */
#ifdef X64_WATCH /* what each register would have in the CPU (recomp.py --watch) */
    struct {
        uint64_t rax, rcx, rdx, rbx, rsp, rbp, rsi, rdi, r8, r9, r10, r11, r12, r13, r14, r15;
        x64_half v0, v1, v2, v3, v4, v5, v6, v7, v8, v9, v10, v11, v12, v13, v14, v15;
        x64_half h0, h1, h2, h3, h4, h5, h6, h7, h8, h9, h10, h11, h12, h13, h14, h15;
    } truth;
#endif
};

#ifdef X64_WATCH
#define X64_TRUTH(name) (ctx->truth.name)
#define X64_NOW(name) (void)(ctx->truth.name = name)
#define X64_SAW(at, what, saving, name) do { if (__builtin_expect(name != ctx->truth.name, 0)) { \
        static uint8_t told; \
        if (!told) { told = 1; x64_watch(at, what, saving, #name, name, ctx->truth.name); } \
        name = ctx->truth.name; } } while (0)
#define X64_SAW_HALF(at, what, saving, name) do { const x64_half differs = name ^ ctx->truth.name; \
        if (__builtin_expect((differs[0] | differs[1]) != 0, 0)) { \
            static uint8_t told; \
            if (!told) { told = 1; x64_watch(at, what, saving, #name, name[0], ctx->truth.name[0]); } \
            name = ctx->truth.name; } } while (0)
/* Says that what an instruction is about to read is not what it should be. Many differences are of no harm: registers with
 * nothing in them, that are only saved, or read because another part of them is written. */
void x64_watch(uint64_t at, const char *what, int saving, const char *name, uint64_t value, uint64_t truth);
void x64_watch_arguments(const X64Ctx *ctx, uint32_t number, const char *name); /* the same for a function of the system */
#endif

/* Memory of the guest: any alignment, any type */
typedef uint16_t __attribute__((may_alias, aligned(1))) x64_u16;
typedef uint32_t __attribute__((may_alias, aligned(1))) x64_u32;
typedef uint64_t __attribute__((may_alias, aligned(1))) x64_u64;
#define X64_M8(address) (*(uint8_t *)(uintptr_t)(address))
#define X64_M16(address) (*(x64_u16 *)(uintptr_t)(address))
#define X64_M32(address) (*(x64_u32 *)(uintptr_t)(address))
#define X64_M64(address) (*(x64_u64 *)(uintptr_t)(address))

/* Barriers that recomp/order.py puts in the translated code, so that other threads see its loads and stores in the
 * order x86 promises: what comes after waits for the loads (LOADS), what is stored after waits for the stores
 * (STORES), or both. When a function calls or returns, its stores and its loads of data (the vector registers) may still
 * be on their way. So a native function called by translated code starts with X64_ORDER_ALL() and, if it reads memory
 * that other threads write, ends with X64_ORDER_LOADS(). X64_UNORDERED leaves them out, only to measure what they cost. */
#if defined(X64_ORDER_WATCH) /* tests/recomp/order_watch.c */
void x64_order_watch(int loads, int stores);
void x64_order_data(int on); /* are the next accesses of data? 2: only the loads */
void x64_order_loaded(void); /* the last load is one that the rest waits for; the ones before it are not */
void x64_order_chained(void); /* the last load is one that the rest waits for if it takes `chain` */
void x64_order_takes(int on); /* do the next accesses take it? */
#define X64_DATA(on) x64_order_data(on)
#define X64_TAKES(on) x64_order_takes(on)
#define X64_IN_CHAIN() x64_order_chained()
#define X64_LOADED() x64_order_loaded()
#define X64_ORDER_LOADS() x64_order_watch(1, 0)
#define X64_ORDER_STORES() x64_order_watch(0, 1)
#define X64_ORDER_ALL() x64_order_watch(1, 1)
#elif defined(X64_UNORDERED)
#define X64_ORDER_LOADS() __asm__ volatile("" : : : "memory")
#define X64_ORDER_STORES() X64_ORDER_LOADS()
#define X64_ORDER_ALL() X64_ORDER_LOADS()
#elif defined(__aarch64__)
#define X64_ORDER_LOADS() __asm__ volatile("dmb ishld" : : : "memory")
#define X64_ORDER_STORES() __asm__ volatile("dmb ishst" : : : "memory")
#define X64_ORDER_ALL() __asm__ volatile("dmb ish" : : : "memory")
#else /* the CPU does it by itself; only the compiler has to be told */
#define X64_ORDER_LOADS() __asm__ volatile("" : : : "memory")
#define X64_ORDER_STORES() X64_ORDER_LOADS()
#define X64_ORDER_ALL() X64_ORDER_LOADS()
#endif

#ifndef X64_DATA
#define X64_DATA(on) (void)0
#define X64_TAKES(on) (void)0
#define X64_IN_CHAIN() X64_ORDER_LOADS()
#define X64_LOADED() X64_ORDER_LOADS()
#endif

/* This memory will be read, or written, after the next barriers (recomp/soon.py). It changes nothing: with X64_NOT_SOON it is
 * left out, to measure what it gives. sure: it always gets there */
#if defined(X64_ORDER_WATCH)
void x64_order_soon(uint64_t address, int sure);
#define X64_SOON(address, write, sure) x64_order_soon(address, sure)
#elif defined(__aarch64__) && !defined(X64_NOT_SOON)
#define X64_SOON(address, write, sure) __builtin_prefetch((const void *)(uintptr_t)(address), write, 3)
#else
#define X64_SOON(address, write, sure) (void)(address)
#endif

/* A load that everything after it waits for. ARM has an instruction for that, which costs about half of a barrier, but
 * it refuses an address that is not a multiple of the size. */
#if defined(__aarch64__) && !defined(X64_UNORDERED)
#define X64_LOAD(bits) \
    static inline uint##bits##_t x64_load##bits(uint64_t address) { \
        if (__builtin_expect((address & (bits / 8 - 1)) == 0, 1)) \
            return __atomic_load_n((const uint##bits##_t *)(uintptr_t)address, __ATOMIC_ACQUIRE); \
        const uint##bits##_t value = X64_M##bits(address); \
        X64_ORDER_LOADS(); \
        return value; \
    }
#else
#define X64_LOAD(bits) \
    static inline uint##bits##_t x64_load##bits(uint64_t address) { \
        const uint##bits##_t value = X64_M##bits(address); \
        X64_LOADED(); \
        return value; \
    }
#endif
X64_LOAD(8)
X64_LOAD(16)
X64_LOAD(32)
X64_LOAD(64)
#undef X64_LOAD

/* A load that leaves a 0 made of what it loaded, for the addresses of the next ones: ARM does not start them before it.
 * The compiler may not see that it is a 0. Cheaper than x64_load, any address will do, and the rest of the code goes on.
 * X64_LDAR uses x64_load in its place, to compare: what goes wrong in only one of the two comes from here. */
#if defined(__aarch64__) && defined(X64_LDAR)
#define X64_CHAIN(bits, load) \
    static inline uint##bits##_t x64_chain##bits(uint64_t *chain, uint64_t address) { (void)chain; return x64_load##bits(address); }
#elif defined(__aarch64__) && !defined(X64_UNORDERED)
#define X64_CHAIN(bits, load) \
    static inline uint##bits##_t x64_chain##bits(uint64_t *chain, uint64_t address) { \
        uint64_t value; \
        __asm__ volatile(load "\n\teor %1, %0, %0" : "=&r"(value), "=r"(*chain) : "m"(X64_M##bits(address))); \
        return (uint##bits##_t)value; \
    }
#else
#define X64_CHAIN(bits, load) \
    static inline uint##bits##_t x64_chain##bits(uint64_t *chain, uint64_t address) { \
        const uint##bits##_t value = X64_M##bits(address); \
        (void)chain; \
        X64_IN_CHAIN(); \
        return value; \
    }
#endif
X64_CHAIN(8, "ldrb %w0, %2")
X64_CHAIN(16, "ldrh %w0, %2")
X64_CHAIN(32, "ldr %w0, %2")
X64_CHAIN(64, "ldr %0, %2")
#undef X64_CHAIN

/* The PS4 starts every thread with this: denormals count as zero and are never produced */
enum { X64_MXCSR_PS4 = 0x9fc0 };

/* Around every run of translated code in a thread: puts the guest's floating point mode in the CPU, and back */
void x64_enter(X64Ctx *ctx);
void x64_leave(X64Ctx *ctx);
void x64_set_mxcsr(X64Ctx *ctx, uint32_t mxcsr);

uint64_t x64_get_rflags(const X64Ctx *ctx);
void x64_set_rflags(X64Ctx *ctx, uint64_t flags);

/* Runs the function at an address, until its RET */
void x64_dispatch(X64Ctx *ctx, uint64_t address);

/* Provided by the program: something translated code cannot go on from (invalid instruction, division by zero,
 * a call to an address that is not a function...). Should not return. */
void x64_trap(X64Ctx *ctx, uint64_t address, const char *what);

/* A loop without calls may be waiting for another thread: let it run once in a while */
void x64_yield(void);
#define X64_SPIN_POINT(spins) do { if (__builtin_expect((++(spins) & 0xfff) == 0, 0)) x64_yield(); } while (0)

/* PF: even number of ones in the low byte */
static inline uint8_t x64_parity(uint8_t value) {
    value ^= value >> 4;
    return (0x9669 >> (value & 15)) & 1;
}

/* DIV and IDIV: 0 when the CPU would refuse it (division by zero, or a result that does not fit) */
#define X64_DIVISION(w, wide) \
    static inline int x64_div##w(wide a, uint##w##_t b, uint##w##_t *q, uint##w##_t *r) { \
        if (b == 0 || (wide)(a / b) >> w != 0) return 0; \
        *q = (uint##w##_t)(a / b); \
        *r = (uint##w##_t)(a % b); \
        return 1; \
    } \
    static inline int x64_idiv##w(wide a, uint##w##_t b, uint##w##_t *q, uint##w##_t *r) { \
        const int a_negative = (int)(a >> (2 * w - 1)), b_negative = b >> (w - 1), negative = a_negative != b_negative; \
        if (a_negative) a = (wide)-a; \
        if (b_negative) b = (uint##w##_t)-b; \
        if (b == 0 || a / b > ((wide)1 << (w - 1)) - !negative) return 0; \
        *q = (uint##w##_t)(a / b); \
        *r = (uint##w##_t)(a % b); \
        if (negative) *q = (uint##w##_t)-*q; \
        if (a_negative) *r = (uint##w##_t)-*r; \
        return 1; \
    }
X64_DIVISION(8, uint16_t)
X64_DIVISION(16, uint32_t)
X64_DIVISION(32, uint64_t)
X64_DIVISION(64, unsigned __int128)
#undef X64_DIVISION

/* Indivisible operations: an address that the Switch would refuse stops the program with a message, on the PC too */
static inline uint64_t x64_aligned(X64Ctx *ctx, uint64_t address, unsigned size) {
    if (__builtin_expect((address & (size - 1)) != 0, 0)) x64_trap(ctx, address, "operação atômica em endereço desalinhado");
    return address;
}

/* CMPXCHG16B: true when the value was {low, high} and became {new_low, new_high}; the old one goes to low and high */
static inline int x64_cas128(uint64_t address, uint64_t *low, uint64_t *high, uint64_t new_low, uint64_t new_high) {
    uint64_t old_low, old_high;
#ifdef __aarch64__
    uint32_t failed;
    int equal;
    do {
        __asm__ volatile("ldaxp %0, %1, [%2]" : "=&r"(old_low), "=&r"(old_high) : "r"(address) : "memory");
        equal = old_low == *low && old_high == *high;
        /* when it differs, what was read is stored again: only a store that worked proves both halves are from
         * the same moment */
        __asm__ volatile("stlxp %w0, %2, %3, [%1]" : "=&r"(failed) : "r"(address), "r"(equal ? new_low : old_low),
                         "r"(equal ? new_high : old_high) : "memory");
    } while (failed);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
#else
    uint8_t equal;
    old_low = *low; old_high = *high;
    __asm__ volatile("lock cmpxchg16b %2\n\tsete %3" : "+a"(old_low), "+d"(old_high),
                     "+m"(*(unsigned char (*)[16])(uintptr_t)address), "=q"(equal) : "b"(new_low), "c"(new_high) : "cc", "memory");
    X64_ORDER_ALL(); /* done by the instruction */
#endif
    *low = old_low; *high = old_high;
    return equal;
}

#include "x64simd.h"
#include "x64fpu.h"
#endif
