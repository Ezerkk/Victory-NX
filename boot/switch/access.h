/* SPDX-License-Identifier: GPL-2.0-or-later
 * Where a thread that was stopped is about to read or write, from its registers and its code. For profile.c, which says to
 * what memory the accesses that wait for others (recomp/order.py) go. It only reads the code, and gives up when in doubt. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

static inline bool access_is_dmb(uint32_t code, bool *loads) { /* before a store. loads: does it wait for the loads too? */
    if (code != 0xd5033abf && code != 0xd5033bbf) return false; /* DMB ISHST, DMB ISH */
    *loads = code == 0xd5033bbf;
    return true;
}
/* The address of a store, or false if it is not one. x: x0 to x30 and SP */
static inline bool access_store(uint32_t code, const uint64_t x[32], uint64_t *address, uint32_t *uses) {
    const uint32_t n = code >> 5 & 31, m = code >> 16 & 31, size = code >> 30, kind = code >> 22 & 3;
    const bool vector = code >> 26 & 1;
    *uses = UINT32_C(1) << n;
    if ((code & 0x3a000000) == 0x28000000) { /* STP, STNP */
        if (code >> 22 & 1) return false;
        const int32_t offset = (int32_t)(code << 10) >> 25;
        *address = x[n] + (uint64_t)((code >> 23 & 3) == 1 ? 0 : (int64_t)offset * (vector ? 4 << size : size >> 1 ? 8 : 4));
        return true;
    }
    if ((code & 0x3a000000) != 0x38000000 || !(kind == 0 || (vector && kind == 2))) return false;
    const uint32_t scale = vector && kind == 2 ? 4 : size;
    if (code >> 24 & 1) { *address = x[n] + ((uint64_t)(code >> 10 & 0xfff) << scale); return true; }
    if (!(code >> 21 & 1)) { /* the offset of the ones that write the base after the store does not count */
        const uint32_t way = code >> 10 & 3;
        if (way == 2) return false;
        *address = x[n] + (uint64_t)(way == 1 ? 0 : (int64_t)((int32_t)(code << 11) >> 23));
        return true;
    }
    if ((code >> 10 & 3) != 2) return false;
    uint64_t more = m == 31 ? 0 : x[m];
    if (m != 31) *uses |= UINT32_C(1) << m;
    switch (code >> 13 & 7) {
    case 2: more = (uint32_t)more; break;
    case 3: case 7: break;
    case 6: more = (uint64_t)(int64_t)(int32_t)more; break;
    default: return false;
    }
    *address = x[n] + (code >> 12 & 1 ? more << scale : more);
    return true;
}
/* The registers that an instruction may write: too many is of no harm */
static inline uint32_t access_writes(uint32_t code) {
    uint32_t written = UINT32_C(1) << (code & 31);
    if ((code & 0x0a000000) != 0x08000000) return written;
    const bool pair = (code & 0x3a000000) == 0x28000000; /* memory */
    if (pair) written |= UINT32_C(1) << (code >> 10 & 31);
    if (pair ? code >> 23 & 1 : (code & 0x3b200400) == 0x38000400) written |= UINT32_C(1) << (code >> 5 & 31); /* the base too */
    return written;
}
/* The store after a barrier near where the thread is. at: the next instruction to run, with 4 before it and 8 from it on
 * that can be read. The registers have to be the ones that the store uses */
static inline bool access_after_barrier(const uint32_t *at, const uint64_t x[32], bool *loads, uint64_t *address) {
    for (int start = 1; start >= -2; --start) {
        if (!access_is_dmb(at[start], loads)) continue;
        uint32_t written = 0, uses;
        for (int i = start + 1; i < start + 6; ++i) {
            if (access_store(at[i], x, address, &uses)) {
                for (int k = i; k < 0; ++k) written |= access_writes(at[k]); /* it already ran, and maybe others after it */
                return !(uses & written);
            }
            bool other;
            if (access_is_dmb(at[i], &other)) return false;
            if ((at[i] & 0x1c000000) == 0x14000000) return false; /* goes somewhere else */
            if (i >= 0) written |= access_writes(at[i]);
        }
        return false;
    }
    return false;
}
