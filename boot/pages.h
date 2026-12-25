/* SPDX-License-Identifier: GPL-2.0-or-later
 * One bit for each page of a range. Who draws asks of thousands of pieces in each frame whether they are there, so it asks
 * without a lock and by 64 pages at a time; who changes the bits has a lock against the others that change them. */
#ifndef VICTORY_PAGES_H
#define VICTORY_PAGES_H
#include <stdbool.h>
#include <stdint.h>

/* All the pages in [page, end) are in this state */
static inline bool pages_are(const uint64_t *bits, uint64_t page, uint64_t end, bool used) {
    while (page < end) {
        const uint64_t shift = page % 64, some = end - page < 64 - shift ? end - page : 64 - shift;
        const uint64_t mask = (some == 64 ? ~UINT64_C(0) : (UINT64_C(1) << some) - 1) << shift;
        if ((__atomic_load_n(&bits[page / 64], __ATOMIC_RELAXED) & mask) != (used ? mask : 0)) return false;
        page += some;
    }
    return true;
}
/* True: it was not so */
static inline bool pages_set(uint64_t *bits, uint64_t page, bool used) {
    const uint64_t bit = UINT64_C(1) << page % 64, now = bits[page / 64];
    if (((now & bit) != 0) == used) return false;
    __atomic_store_n(&bits[page / 64], now ^ bit, __ATOMIC_RELAXED);
    return true;
}
#endif
