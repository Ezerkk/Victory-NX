/* SPDX-License-Identifier: GPL-2.0-or-later
 * Helpers of the SSE/AVX code written by recomp/simd.py.
 * Adapted from switch/include/x64simd.h of OlympusPort, by KaueSantosOFC. */
#ifndef VICTORY_X64SIMD_H
#define VICTORY_X64SIMD_H
#include <math.h>
#include <stdint.h>
#include <string.h>

/* A register, as lanes; in xh_ and xv_, h is 128 bits and v is 256 */
#define xh(value) ((X64Half){.v = (value)})
static inline X64Vec xv(x64_half low, x64_half high) {
    X64Vec r;
    r.half[0].v = low;
    r.half[1].v = high;
    return r;
}

/* order_watch.c must see one access for each instruction: otherwise, when only some lanes matter, the compiler reads
 * only them, one by one */
#ifdef X64_ORDER_WATCH
#define X64_WHOLE(v) __asm__("" : "+m"(v))
#else
#define X64_WHOLE(v) (void)0
#endif

/* Loads clear the lanes that they do not fill. The ordered ones are of up to 8 bytes, with x64_load's order. */
#define X64_PARTIAL_LOAD(name, l8, l16, l32, l64) \
    static inline X64Half name(uint64_t address, int bytes) { \
        X64Half v = {.v = {0}}; \
        switch (bytes) { \
        case 1: v.u8[0] = l8(address); break; \
        case 2: v.u16[0] = l16(address); break; \
        case 4: v.u32[0] = l32(address); break; \
        case 8: v.u64[0] = l64(address); break; \
        default: memcpy(&v, (const void *)(uintptr_t)address, 16); X64_WHOLE(v); \
        } \
        return v; \
    }
X64_PARTIAL_LOAD(xh_load, X64_M8, X64_M16, X64_M32, X64_M64)
X64_PARTIAL_LOAD(xh_load_ordered, x64_load8, x64_load16, x64_load32, x64_load64)
#undef X64_PARTIAL_LOAD

static inline X64Vec xv_load(uint64_t address, int bytes) {
    X64Vec v;
    if (bytes < 32) return xv(xh_load(address, bytes).v, (x64_half){0});
#ifdef X64_ORDER_WATCH
    memcpy(&v, (const void *)(uintptr_t)address, 32);
    X64_WHOLE(v);
#else
    memcpy(&v.half[0], (const void *)(uintptr_t)address, 16);
    memcpy(&v.half[1], (const void *)(uintptr_t)(address + 16), 16);
#endif
    return v;
}
static inline X64Vec xv_load_ordered(uint64_t address, int bytes) { return xv(xh_load_ordered(address, bytes).v, (x64_half){0}); }

static inline void xh_store(uint64_t address, X64Half v, int bytes) {
    switch (bytes) {
    case 4: X64_M32(address) = v.u32[0]; break;
    case 8: X64_M64(address) = v.u64[0]; break;
    default: X64_WHOLE(v); memcpy((void *)(uintptr_t)address, &v, (size_t)bytes);
    }
}
static inline void xv_store(uint64_t address, X64Vec v) {
#ifdef X64_ORDER_WATCH
    X64_WHOLE(v);
    memcpy((void *)(uintptr_t)address, &v, 32);
#else
    memcpy((void *)(uintptr_t)address, &v.half[0], 16);
    memcpy((void *)(uintptr_t)(address + 16), &v.half[1], 16);
#endif
}

/* What MINPS and MAXPS give: with the PS4's MXCSR, a denormal comes out as zero even though nothing was calculated.
 * Done on the bits, because a comparison and a selection alone leave it as it was. */
static inline uint32_t xv_flush32(float x) {
    uint32_t bits;
    memcpy(&bits, &x, 4);
    return bits & 0x7f800000 ? bits : bits & 0x80000000;
}
static inline uint64_t xv_flush64(double x) {
    uint64_t bits;
    memcpy(&bits, &x, 8);
    return bits & 0x7ff0000000000000 ? bits : bits & 0x8000000000000000;
}

/* Predicates of CMPPS and the others. Signaling and quiet ones only differ in exceptions, which are masked. */
static inline int xv_compare(double a, double b, int predicate) {
    switch (predicate & 15) {
    case 0: return a == b;
    case 1: return a < b;
    case 2: return a <= b;
    case 3: return a != a || b != b;
    case 4: return a != b;
    case 5: return !(a < b);
    case 6: return !(a <= b);
    case 7: return a == a && b == b;
    case 8: return !(a < b) && !(a > b);
    case 9: return !(a >= b);
    case 10: return !(a > b);
    case 11: return 0;
    case 12: return a < b || a > b;
    case 13: return a >= b;
    case 14: return a > b;
    default: return 1;
    }
}

/* ROUNDPS and the others: bit 2 takes the mode of MXCSR, which is the CPU's while translated code runs */
static inline float xv_roundf(float x, int mode) {
    switch (mode & 4 ? 4 : mode & 3) {
    case 0: return __builtin_roundevenf(x);
    case 1: return floorf(x);
    case 2: return ceilf(x);
    case 3: return truncf(x);
    default: return nearbyintf(x);
    }
}
static inline double xv_round(double x, int mode) {
    switch (mode & 4 ? 4 : mode & 3) {
    case 0: return __builtin_roundeven(x);
    case 1: return floor(x);
    case 2: return ceil(x);
    case 3: return trunc(x);
    default: return nearbyint(x);
    }
}

/* Float to integer: x86 answers 0x80000000 to NaN and to anything out of range, ARM answers 0 or the nearest limit */
static inline int32_t xv_to_i32(double x, int truncate) {
    if (!truncate) x = nearbyint(x);
    return x > -2147483649.0 && x < 2147483648.0 ? (int32_t)x : INT32_MIN;
}
static inline int64_t xv_to_i64(double x, int truncate) {
    if (!truncate) x = nearbyint(x);
    return x >= -9223372036854775808.0 && x < 9223372036854775808.0 ? (int64_t)x : INT64_MIN;
}

static inline int16_t xv_sat16(int32_t v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : (int16_t)v; }
#endif
