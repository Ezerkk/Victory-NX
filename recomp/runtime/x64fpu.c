/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "x64ctx.h"

typedef unsigned __int128 u128;
enum { BIAS = 16383, MOST = 0x7fff };
enum { INVALID = 1, DENORMAL = 2, ZERO_DIVIDE = 4, TOO_LARGE = 8, TOO_SMALL = 16, INEXACT = 32 };
enum { NEAREST, DOWN, UP, ZERO_WARD };
static const uint64_t TOP = 1ull << 63, QUIET = 1ull << 62;
static const X64F80 INDEFINITE = {3ull << 62, 0xffff};

/* BAD: encodings that only the 8087 made. The mantissa of FINITE has its highest bit set, also for denormals. */
typedef enum { ZERO, FINITE, INFINITE, QUIET_NAN, SIGNALING_NAN, BAD } Kind;
typedef struct { Kind kind; int sign, exponent, denormal; uint64_t m; } Number;

static Number unpack(X64F80 v) {
    Number n = {FINITE, v.e >> 15, v.e & MOST, 0, v.m};
    if (n.exponent == 0) {
        if (v.m == 0) { n.kind = ZERO; return n; }
        const int shift = __builtin_clzll(v.m);
        n.denormal = 1;
        n.m <<= shift;
        n.exponent = 1 - shift;
    } else if (!(v.m & TOP)) n.kind = BAD;
    else if (n.exponent == MOST) n.kind = v.m == TOP ? INFINITE : v.m & QUIET ? QUIET_NAN : SIGNALING_NAN;
    return n;
}

static X64F80 pack(int sign, int exponent, uint64_t m) { return (X64F80){m, (uint16_t)(sign << 15 | exponent)}; }
static void raise(X64Ctx *ctx, int exceptions) { ctx->fpu.status |= (uint16_t)exceptions; }
static X64F80 invalid(X64Ctx *ctx) { raise(ctx, INVALID); return INDEFINITE; }
static int rounding(const X64Ctx *ctx) { return ctx->fpu.control >> 10 & 3; }
static void set_c1(X64Ctx *ctx, int up) {
    ctx->fpu.status = (uint16_t)((ctx->fpu.status & ~X64_FPU_C1) | (up ? X64_FPU_C1 : 0));
}

/* Whether the part below `unit` makes the rest go up */
static int goes_up(int mode, int sign, u128 value, u128 unit) {
    const u128 rest = value & (unit - 1), half = unit >> 1;
    if (rest == 0) return 0;
    if (mode == NEAREST) return rest > half || (rest == half && (value & unit) != 0);
    return mode == (sign ? DOWN : UP);
}

static u128 shift_right(u128 value, int by) { /* what is lost leaves the last bit set */
    if (by == 0) return value;
    return by > 127 ? value != 0 : value >> by | ((value << (128 - by)) != 0);
}

/* The end of every calculation: `value`, with its highest bit set, becomes a mantissa of `precision` bits. `most` is the
 * exponent of infinity in the result's format. */
typedef struct { int exponent; uint64_t m; } Rounded;
static Rounded finish(X64Ctx *ctx, int sign, int exponent, u128 value, int precision, int most) {
    const int mode = rounding(ctx);
    const u128 unit = (u128)1 << (128 - precision);
    int tiny = 0;
    if (exponent <= 0) { /* tiny or not, as if the exponent had no limit */
        tiny = exponent < 0 || !goes_up(mode, sign, value, unit) || (u128)((value & -unit) + unit) != 0;
        value = shift_right(value, 1 - exponent);
        exponent = 0;
    }
    const int inexact = (value & (unit - 1)) != 0, up = goes_up(mode, sign, value, unit);
    value &= -unit;
    if (up && (value += unit) == 0) { value = (u128)TOP << 64; ++exponent; }
    if (exponent == 0 && value >> 127) exponent = 1;
    if (inexact) raise(ctx, INEXACT | (tiny ? TOO_SMALL : 0));
    set_c1(ctx, up);
    if (exponent >= most) {
        const int infinite = mode == NEAREST || mode == (sign ? DOWN : UP);
        raise(ctx, TOO_LARGE | INEXACT);
        set_c1(ctx, infinite);
        return infinite ? (Rounded){most, TOP} : (Rounded){most - 1, ~0ull << (64 - precision)};
    }
    return (Rounded){exponent, (uint64_t)(value >> 64)};
}

static X64F80 finish80(X64Ctx *ctx, int sign, int exponent, u128 value, int precision) {
    const Rounded r = finish(ctx, sign, exponent, value, precision, MOST);
    return pack(sign, r.exponent, r.m);
}

/* Conversions */

static X64F80 widen(int sign, int exponent, uint64_t fraction, int bits, int most) {
    if (exponent == most) return pack(sign, MOST, TOP | fraction << (63 - bits));
    if (exponent) return pack(sign, exponent - (most >> 1) + BIAS, TOP | fraction << (63 - bits));
    if (!fraction) return pack(sign, 0, 0);
    const int shift = __builtin_clzll(fraction);
    return pack(sign, BIAS - (most >> 1) + 64 - bits - shift, fraction << shift);
}
static X64F80 from32(uint32_t v) { return widen((int)(v >> 31), v >> 23 & 0xff, v & 0x7fffff, 23, 0xff); }
static X64F80 from64(uint64_t v) { return widen((int)(v >> 63), v >> 52 & 0x7ff, v & 0xfffffffffffff, 52, 0x7ff); }
X64F80 x64_f80_integer(int64_t value) {
    if (value == 0) return (X64F80){0, 0};
    const uint64_t size = value < 0 ? -(uint64_t)value : (uint64_t)value;
    const int shift = __builtin_clzll(size);
    return pack(value < 0, BIAS + 63 - shift, size << shift);
}

static int denormal32(uint32_t v) { return !(v & 0x7f800000) && v << 1; }
static int denormal64(uint64_t v) { return !(v & 0x7ff0000000000000) && v << 1; }

static void load(X64Ctx *ctx, X64F80 value, int denormal) {
    if (denormal) raise(ctx, DENORMAL);
    if (unpack(value).kind == SIGNALING_NAN) { raise(ctx, INVALID); value.m |= QUIET; }
    x64_fpu_push(ctx, value);
}
void x64_fpu_load32(X64Ctx *ctx, uint32_t bits) { load(ctx, from32(bits), denormal32(bits)); }
void x64_fpu_load64(X64Ctx *ctx, uint64_t bits) { load(ctx, from64(bits), denormal64(bits)); }

/* A denormal of these formats is a normal number in 80 bits, and still has to be noticed */
static X64F80 operand(X64Ctx *ctx, X64F80 value, int denormal) {
    if (denormal && unpack(x64_st(ctx, 0)).kind < QUIET_NAN) raise(ctx, DENORMAL);
    return value;
}
X64F80 x64_fpu_operand32(X64Ctx *ctx, uint32_t bits) { return operand(ctx, from32(bits), denormal32(bits)); }
X64F80 x64_fpu_operand64(X64Ctx *ctx, uint64_t bits) { return operand(ctx, from64(bits), denormal64(bits)); }

static uint64_t narrow(X64Ctx *ctx, X64F80 value, int precision, int most) {
    const Number n = unpack(value);
    const int fraction = precision - 1;
    uint64_t sign = (uint64_t)n.sign, exponent = (uint64_t)most, m = n.m;
    set_c1(ctx, 0);
    if (n.kind == BAD) { raise(ctx, INVALID); sign = 1; m = QUIET; }
    else if (n.kind == SIGNALING_NAN) { raise(ctx, INVALID); m |= QUIET; }
    else if (n.kind == ZERO) exponent = 0;
    else if (n.kind == FINITE) {
        const Rounded r = finish(ctx, n.sign, n.exponent - BIAS + (most >> 1), (u128)n.m << 64, precision, most);
        exponent = (uint64_t)r.exponent;
        m = r.m;
    }
    return sign << (most == 0xff ? 31 : 63) | exponent << fraction | m << 1 >> (64 - fraction);
}
uint32_t x64_fpu_to32(X64Ctx *ctx, X64F80 value) { return (uint32_t)narrow(ctx, value, 24, 0xff); }
uint64_t x64_fpu_to64(X64Ctx *ctx, X64F80 value) { return narrow(ctx, value, 53, 0x7ff); }

/* The integer of a finite number below 2^64, rounded. `*carry`: it became 2^64 */
static uint64_t whole(const Number *n, int mode, int *inexact, int *up, int *carry) {
    const u128 parts = shift_right((u128)n->m << 64, BIAS + 63 - n->exponent);
    *inexact = (uint64_t)parts != 0;
    *up = goes_up(mode, n->sign, parts, (u128)1 << 64);
    const uint64_t result = (uint64_t)(parts >> 64) + (uint64_t)*up;
    *carry = *up && result == 0;
    return result;
}

uint64_t x64_fpu_to_integer(X64Ctx *ctx, X64F80 value, int bits, int truncate) {
    const Number n = unpack(value);
    int inexact = 0, up = 0, carry = 0;
    uint64_t size = 0;
    set_c1(ctx, 0);
    int fits = n.kind == ZERO || (n.kind == FINITE && n.exponent < BIAS + 64);
    if (fits && n.kind == FINITE) {
        size = whole(&n, truncate ? ZERO_WARD : rounding(ctx), &inexact, &up, &carry);
        fits = !carry && size <= (1ull << (bits - 1)) - !n.sign;
    }
    if (!fits) { raise(ctx, INVALID); return 1ull << (bits - 1); }
    if (inexact) raise(ctx, INEXACT);
    set_c1(ctx, up);
    return n.sign ? -size : size;
}

/* Arithmetic */

/* NaNs and bad encodings: true when they decide the result */
static int decided(X64Ctx *ctx, const Number *a, const Number *b, X64F80 *result) {
    if (a->kind == BAD || b->kind == BAD) { *result = invalid(ctx); return 1; }
    const int a_nan = a->kind >= QUIET_NAN, b_nan = b->kind >= QUIET_NAN;
    if (!a_nan && !b_nan) return 0;
    if (a->kind == SIGNALING_NAN || b->kind == SIGNALING_NAN) raise(ctx, INVALID);
    const Number *chosen = a_nan ? a : b;
    if (a_nan && b_nan) {
        if (a->kind != b->kind) chosen = a->kind == QUIET_NAN ? a : b;
        else if (a->m != b->m) chosen = a->m > b->m ? a : b;
        else chosen = a->sign ? b : a;
    }
    *result = pack(chosen->sign, MOST, chosen->m | QUIET);
    return 1;
}

static int precision(const X64Ctx *ctx) { return (const int[]){24, 64, 53, 64}[ctx->fpu.control >> 8 & 3]; }

static X64F80 add(X64Ctx *ctx, Number a, Number b) {
    if (a.kind == INFINITE || b.kind == INFINITE) {
        if (a.kind == b.kind && a.sign != b.sign) return invalid(ctx);
        return pack(a.kind == INFINITE ? a.sign : b.sign, MOST, TOP);
    }
    if (a.kind == ZERO && b.kind == ZERO) return pack(a.sign == b.sign ? a.sign : rounding(ctx) == DOWN, 0, 0);
    if (a.kind == ZERO || (b.kind != ZERO && a.exponent < b.exponent)) { const Number t = a; a = b; b = t; }
    const u128 x = (u128)a.m << 63, y = b.kind == ZERO ? 0 : shift_right((u128)b.m << 63, a.exponent - b.exponent);
    int sign = a.sign;
    u128 sum = x + y;
    if (a.sign != b.sign) {
        if (x == y) return pack(rounding(ctx) == DOWN, 0, 0);
        if (x < y) sign = !sign;
        sum = x < y ? y - x : x - y;
    }
    const int shift = sum >> 64 ? __builtin_clzll((uint64_t)(sum >> 64)) : 64 + __builtin_clzll((uint64_t)sum);
    return finish80(ctx, sign, a.exponent + 1 - shift, sum << shift, precision(ctx));
}

static X64F80 multiply(X64Ctx *ctx, Number a, Number b) {
    const int sign = a.sign ^ b.sign;
    if (a.kind == INFINITE || b.kind == INFINITE) return a.kind == ZERO || b.kind == ZERO ? invalid(ctx) : pack(sign, MOST, TOP);
    if (a.kind == ZERO || b.kind == ZERO) return pack(sign, 0, 0);
    u128 product = (u128)a.m * b.m;
    int exponent = a.exponent + b.exponent - BIAS + 1;
    if (!(product >> 127)) { product <<= 1; --exponent; }
    return finish80(ctx, sign, exponent, product, precision(ctx));
}

static X64F80 divide(X64Ctx *ctx, Number a, Number b) {
    const int sign = a.sign ^ b.sign;
    if (a.kind == b.kind && a.kind != FINITE) return invalid(ctx);
    if (a.kind == INFINITE) return pack(sign, MOST, TOP);
    if (b.kind == INFINITE || a.kind == ZERO) return pack(sign, 0, 0);
    if (b.kind == ZERO) { raise(ctx, ZERO_DIVIDE); return pack(sign, MOST, TOP); }
    const int below = a.m < b.m;
    const u128 first = (u128)a.m << (63 + below), second = (first % b.m) << 64;
    const u128 quotient = (first / b.m) << 64 | second / b.m | (second % b.m != 0);
    return finish80(ctx, sign, a.exponent - b.exponent + BIAS - below, quotient, precision(ctx));
}

X64F80 x64_fpu_arith(X64Ctx *ctx, char op, X64F80 left, X64F80 right) {
    const Number a = unpack(left);
    Number b = unpack(right);
    X64F80 result;
    set_c1(ctx, 0);
    if (decided(ctx, &a, &b, &result)) return result;
    if ((a.denormal || b.denormal) && !(op == '/' && b.kind == ZERO)) raise(ctx, DENORMAL); /* it stops before that */
    if (op == '*') return multiply(ctx, a, b);
    if (op == '/') return divide(ctx, a, b);
    if (op == '-') b.sign = !b.sign;
    return add(ctx, a, b);
}

void x64_fpu_square_root(X64Ctx *ctx) {
    const X64F80 value = x64_st(ctx, 0);
    const Number n = unpack(value);
    X64F80 result = value;
    set_c1(ctx, 0);
    if (!decided(ctx, &n, &n, &result) && n.kind != ZERO) {
        if (n.sign) result = invalid(ctx);
        else if (n.kind == FINITE) {
            if (n.denormal) raise(ctx, DENORMAL);
            const int exponent = n.exponent - BIAS;
            u128 rest = (u128)n.m << (63 + (exponent & 1)), root = 0;
            for (u128 bit = (u128)1 << 126; bit; bit >>= 2) {
                if (rest >= root + bit) { rest -= root + bit; root = (root >> 1) + bit; }
                else root >>= 1;
            }
            /* never exactly in the middle of two: (r + 1/2)^2 is not an integer */
            result = finish80(ctx, 0, (exponent >> 1) + BIAS, root << 64 | (u128)(rest > root) << 63 | (rest != 0), precision(ctx));
        }
    }
    x64_fpu_set(ctx, 0, result);
}

unsigned x64_fpu_compare(X64Ctx *ctx, X64F80 left, X64F80 right, int quiet) {
    const Number a = unpack(left), b = unpack(right);
    set_c1(ctx, 0);
    if (a.kind >= QUIET_NAN || b.kind >= QUIET_NAN) {
        if (!quiet || a.kind > QUIET_NAN || b.kind > QUIET_NAN) raise(ctx, INVALID);
        return X64_FPU_UNORDERED;
    }
    if (a.denormal || b.denormal) raise(ctx, DENORMAL);
    if (a.kind == ZERO && b.kind == ZERO) return X64_FPU_EQUAL;
    if (a.kind == ZERO || b.kind == ZERO || a.sign != b.sign) return (a.kind == ZERO ? !b.sign : a.sign) ? X64_FPU_LESS : 0;
    if (a.exponent == b.exponent && a.m == b.m) return X64_FPU_EQUAL;
    const int smaller = a.exponent != b.exponent ? a.exponent < b.exponent : a.m < b.m;
    return smaller != a.sign ? X64_FPU_LESS : 0;
}

void x64_fpu_condition(X64Ctx *ctx, unsigned codes) {
    ctx->fpu.status = (uint16_t)((ctx->fpu.status & ~X64_FPU_UNORDERED) | codes);
}

void x64_fpu_examine(X64Ctx *ctx) {
    static const uint16_t codes[] = {[ZERO] = X64_FPU_C3, [FINITE] = X64_FPU_C2, [INFINITE] = X64_FPU_C2 | X64_FPU_C0,
                                     [QUIET_NAN] = X64_FPU_C0, [SIGNALING_NAN] = X64_FPU_C0, [BAD] = 0};
    const Number n = unpack(x64_st(ctx, 0));
    const int empty = !(ctx->fpu.used >> ctx->fpu.top & 1);
    x64_fpu_condition(ctx, empty ? X64_FPU_C3 | X64_FPU_C0 : n.denormal ? X64_FPU_C3 | X64_FPU_C2 : codes[n.kind]);
    set_c1(ctx, n.sign);
}

void x64_fpu_sign(X64Ctx *ctx, int keep, int flip) {
    X64F80 value = x64_st(ctx, 0);
    value.e = (uint16_t)((value.e & (keep ? 0xffff : MOST)) ^ (flip ? 0x8000 : 0));
    set_c1(ctx, 0);
    x64_fpu_set(ctx, 0, value);
}

void x64_fpu_constant(X64Ctx *ctx, int which) {
    /* The value below the exact one, and whether the nearest is the next */
    static const struct { uint64_t m; uint16_t e; uint8_t next, exact; } constants[] = {
        {0x8000000000000000, 0x3fff, 0, 1},  /* 1 */
        {0xd49a784bcd1b8afe, 0x4000, 0, 0},  /* log2(10) */
        {0xb8aa3b295c17f0bb, 0x3fff, 1, 0},  /* log2(e) */
        {0xc90fdaa22168c234, 0x4000, 1, 0},  /* pi */
        {0x9a209a84fbcff798, 0x3ffd, 1, 0},  /* log10(2) */
        {0xb17217f7d1cf79ab, 0x3ffe, 1, 0},  /* ln(2) */
        {0, 0, 0, 1}};
    const int i = which - 0xe8, mode = rounding(ctx);
    const int next = constants[i].exact ? 0 : mode == NEAREST ? constants[i].next : mode == UP;
    x64_fpu_push(ctx, (X64F80){constants[i].m + (uint64_t)next, constants[i].e});
}

void x64_fpu_round(X64Ctx *ctx) {
    X64F80 value = x64_st(ctx, 0);
    const Number n = unpack(value);
    set_c1(ctx, 0);
    if (!decided(ctx, &n, &n, &value) && n.kind == FINITE && n.exponent < BIAS + 63) {
        int inexact, up, carry;
        if (n.denormal) raise(ctx, DENORMAL);
        const uint64_t size = whole(&n, rounding(ctx), &inexact, &up, &carry);
        if (inexact) raise(ctx, INEXACT);
        set_c1(ctx, up);
        value = pack(n.sign, 0, 0);
        if (size) {
            const int shift = __builtin_clzll(size);
            value = pack(n.sign, BIAS + 63 - shift, size << shift);
        }
    }
    x64_fpu_set(ctx, 0, value);
}

void x64_fpu_scale(X64Ctx *ctx) {
    X64F80 value = x64_st(ctx, 0);
    const Number a = unpack(value), b = unpack(x64_st(ctx, 1));
    set_c1(ctx, 0);
    if (!decided(ctx, &a, &b, &value)) {
        if (b.kind == INFINITE) {
            if (a.kind == (b.sign ? INFINITE : ZERO)) value = invalid(ctx);
            else {
                if (a.denormal) raise(ctx, DENORMAL);
                value = b.sign ? pack(a.sign, 0, 0) : pack(a.sign, MOST, TOP);
            }
        } else {
            if (a.denormal || b.denormal) raise(ctx, DENORMAL);
            if (a.kind == FINITE) {
                int by = 0;
                if (b.kind == ZERO) by = 0;
                else if (b.exponent >= BIAS + 17) by = 1 << 17; /* out of any range */
                else if (b.exponent >= BIAS) by = (int)(b.m >> (63 - (b.exponent - BIAS)));
                value = finish80(ctx, a.sign, a.exponent + (b.sign ? -by : by), (u128)a.m << 64, 64);
            }
        }
    }
    x64_fpu_set(ctx, 0, value);
}

void x64_fpu_extract(X64Ctx *ctx) {
    X64F80 value = x64_st(ctx, 0), exponent = value;
    const Number n = unpack(value);
    set_c1(ctx, 0);
    if (decided(ctx, &n, &n, &value)) exponent = value;
    else if (n.kind == INFINITE) exponent = pack(0, MOST, TOP);
    else if (n.kind == ZERO) { raise(ctx, ZERO_DIVIDE); exponent = pack(1, MOST, TOP); }
    else {
        if (n.denormal) raise(ctx, DENORMAL);
        exponent = x64_f80_integer(n.exponent - BIAS);
        value = pack(n.sign, BIAS, n.m);
    }
    x64_fpu_set(ctx, 0, exponent);
    x64_fpu_push(ctx, value);
}

void x64_fpu_remainder(X64Ctx *ctx, int nearest) {
    X64F80 value = x64_st(ctx, 0);
    const Number a = unpack(value), b = unpack(x64_st(ctx, 1));
    unsigned quotient = 0; /* only its last bits matter */
    int valid = 0;
    set_c1(ctx, 0);
    ctx->fpu.status &= (uint16_t)~X64_FPU_C2;
    if (!decided(ctx, &a, &b, &value)) {
        if (a.kind == INFINITE || b.kind == ZERO) value = invalid(ctx);
        else {
            valid = 1;
            if (a.denormal || b.denormal) raise(ctx, DENORMAL);
            const int distance = a.exponent - b.exponent;
            if (a.kind == FINITE && (value.m & TOP)) value.e = (uint16_t)(a.sign << 15 | a.exponent); /* 2^-16382 has two encodings */
            if (a.kind == FINITE && b.kind == FINITE && distance >= -nearest) {
                u128 rest = a.m;
                int sign = a.sign, exponent = b.exponent;
                if (distance < 0) { /* between a quarter and one */
                    --exponent;
                    if (a.m > b.m) { rest = ((u128)b.m << 1) - a.m; sign = !sign; quotient = 1; }
                } else {
                    for (int i = distance;; --i, rest <<= 1) {
                        quotient <<= 1;
                        if (rest >= b.m) { rest -= b.m; quotient |= 1; }
                        if (i == 0) break;
                    }
                    if (nearest && (rest << 1 > b.m || (rest << 1 == b.m && (quotient & 1)))) {
                        rest = b.m - rest;
                        sign = !sign;
                        ++quotient;
                    }
                }
                if (rest == 0) value = pack(a.sign, 0, 0);
                else {
                    const int shift = rest >> 64 ? -1 : __builtin_clzll((uint64_t)rest);
                    value = finish80(ctx, sign, exponent - shift, rest << (64 + shift), 64);
                }
            }
        }
    }
    if (valid) x64_fpu_condition(ctx, (quotient & 4 ? X64_FPU_C0 : 0) | (quotient & 2 ? X64_FPU_C3 : 0));
    set_c1(ctx, quotient & 1);
    x64_fpu_set(ctx, 0, value);
}

/* State */

void x64_fpu_reset(X64Ctx *ctx) {
    ctx->fpu.control = X64_FPU_CONTROL_PS4;
    ctx->fpu.status = 0;
    ctx->fpu.top = ctx->fpu.used = 0;
}

uint16_t x64_fpu_status(const X64Ctx *ctx) {
    const int wanted = ctx->fpu.status & ~ctx->fpu.control & 0x3f; /* an exception that should interrupt */
    return (uint16_t)(ctx->fpu.status | ctx->fpu.top << 11 | (wanted ? 0x8080 : 0));
}

void x64_fpu_store_environment(X64Ctx *ctx, uint64_t address) {
    uint32_t tags = 0;
    for (int i = 0; i < 8; ++i) {
        const Number n = unpack(ctx->fpu.st[i]);
        const uint32_t tag = !(ctx->fpu.used >> i & 1) ? 3 : n.kind == ZERO ? 1 : n.kind == FINITE && !n.denormal ? 0 : 2;
        tags |= tag << (2 * i);
    }
    X64_M32(address) = 0xffff0000u | ctx->fpu.control;
    X64_M32(address + 4) = 0xffff0000u | x64_fpu_status(ctx);
    X64_M32(address + 8) = 0xffff0000u | tags;
    memset((void *)(uintptr_t)(address + 12), 0, 12);
    X64_M32(address + 24) = 0xffff0000u;
    ctx->fpu.control |= 0x3f;
}

void x64_fpu_load_environment(X64Ctx *ctx, uint64_t address) {
    const uint16_t status = X64_M16(address + 4), tags = X64_M16(address + 8);
    ctx->fpu.control = (X64_M16(address) & 0x1f3f) | 0x40;
    ctx->fpu.status = status & 0x477f;
    ctx->fpu.top = status >> 11 & 7;
    ctx->fpu.used = 0;
    for (int i = 0; i < 8; ++i) if ((tags >> (2 * i) & 3) != 3) ctx->fpu.used |= (uint8_t)(1 << i);
}
