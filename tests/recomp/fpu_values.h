/* SPDX-License-Identifier: GPL-2.0-or-later
 * Numbers of 80 bits for the tests, with the ones where a mistake would show. `next` gives 64 random bits. */
#ifndef VICTORY_RECOMP_FPU_VALUES_H
#define VICTORY_RECOMP_FPU_VALUES_H
#include "x64ctx.h"

static X64F80 random_f80(uint64_t (*next)(void)) {
    static const X64F80 special[] = {
        {0, 0}, {0, 0x8000}, {1ull << 63, 0x3fff}, {1ull << 63, 0xbfff}, {1ull << 63, 0x7fff}, {1ull << 63, 0xffff}, /* 0, 1, infinity */
        {0xc000000000000000, 0xffff}, {0xc000000000001234, 0x7fff}, {0x8000000000000001, 0x7fff}, {0xbfffffffffffffff, 0xffff}, /* NaN */
        {1, 0}, {0x7fffffffffffffff, 0x8000}, {0x8000000000000000, 0}, {0x8000000000000000, 1}, {~0ull, 0x7ffe}, /* the smallest and largest */
        {0x4000000000000000, 0x3fff}, {0, 0x7fff}, {0x4000000000000000, 0x7fff},                                 /* bad encodings */
        {0x8000000000000000, 0x401e}, {0x8000000000000000, 0xc01e}, {0x8000000000000000, 0x403e}, {0x8000000000000000, 0xc03e},
        {0x8000000000000000, 0x400e}, {0x8000000000000000, 0xc00e}, {~0ull, 0x403d}, {~0ull, 0x401d}, {~0ull, 0x400d}, /* limits of integers */
        {0xfffffe0000000000, 0x407e}, {0xffffff0000000000, 0x407e}, {0xffffff8000000000, 0x407e},
        {0xfffffffffffff800, 0x43fe}, {0xfffffffffffffc00, 0x43fe}, {~0ull, 0x43fe}, {~0ull, 0x3f80}, {~0ull, 0x3c00}}; /* of float and double */
    const uint64_t kind = next(), sign = kind >> 32 & 0x8000;
    X64F80 v;
    if (kind % 8 == 0) return special[(kind >> 8) % (sizeof special / sizeof *special)];
    v.m = next();
    switch (kind >> 8 & 7) { /* few bits, also at the places where a result is rounded */
    case 0: v.m = 1ull << 63 | 1ull << (v.m & 63); break;
    case 1: v.m = ~0ull << (v.m & 63); break;
    case 2: v.m &= ~0ull << 40; break;
    case 3: v.m = (v.m & ~0ull << 11) | 1 << 10; break;
    case 4: v.m = (v.m & ~0ull << 11) | ((1 << 10) - 1); break;
    default:;
    }
    v.m |= 1ull << 63;
    uint64_t e;
    switch (kind >> 16 & 7) {
    case 0: e = next() & 0x7fff; break;
    case 1: e = next() % 140; break;                      /* may end as a denormal */
    case 2: e = 0x7ffe - next() % 140; break;
    case 3: e = 0x3f81 - 30 + next() % 40; break;         /* the same in a float and in a double */
    case 4: e = 0x3c01 - 60 + next() % 70; break;
    default: e = 0x3fff - 20 + next() % 90;
    }
    if (e == 0x7fff) e = 0x7ffe;
    if (e == 0 && (kind >> 24 & 1)) v.m >>= 1;
    v.e = (uint16_t)(e | sign);
    return v;
}

static uint16_t random_control(uint64_t (*next)(void)) {
    const uint64_t v = next();
    static const uint16_t precision[] = {0x300, 0x300, 0x200, 0};
    return (uint16_t)(0x7f | precision[v & 3] | (v & 4 ? (v >> 4 & 3) << 10 : 0));
}
#endif
