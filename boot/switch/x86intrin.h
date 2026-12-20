/* SPDX-License-Identifier: GPL-2.0-or-later
 * The only thing that PS4 Core takes from here is the clock that the processor counts */
#include <stdint.h>
static inline uint64_t __rdtsc(void) {
    uint64_t value;
    __asm__ volatile("mrs %0, cntpct_el0" : "=r"(value));
    return value;
}
