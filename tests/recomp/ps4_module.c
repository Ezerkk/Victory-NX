/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "ps4_guest.h"

PUBLIC _Thread_local uint64_t module_thread = 1000;
static _Thread_local uint64_t filled = 7, empty[5];
#ifdef GUEST
static _Thread_local _Alignas(64) uint64_t aligned = 3;
#else
static _Thread_local uint64_t aligned = 3; /* so that nothing is asked of the system that runs the native copy */
#endif
static uint64_t started;

static uint64_t misaligned(void) {
#ifdef GUEST
    uint64_t address = (uint64_t)(uintptr_t)&aligned;
    __asm__("" : "+r"(address)); /* the compiler would say 0 without looking */
    return address % 64;
#else
    return 0;
#endif
}

static uint64_t multiply(uint64_t a, uint64_t b) { return a * b + started; }
static uint64_t rotate(uint64_t a, uint64_t b) { return a << (b & 63) | a >> (-b & 63); }

PUBLIC uint64_t module_add(uint64_t a, uint64_t b) { return a + b * 3; }
/* By name, not by address: the linker leaves both to the loader */
PUBLIC const Operation module_operations[3] = {module_add, multiply, rotate};
PUBLIC uint64_t module_values[8] = {1, 2, 3};
static uint64_t *const last_value = &module_values[7];

PUBLIC uint64_t module_start(uint64_t size, const void *arguments) {
    started += 11 + size + (arguments != 0);
    *last_value = 99;
    return 0;
}

PUBLIC double module_float(double a, float b) { return a * 0.5 + (double)host_half(b); }

PUBLIC void module_fill(uint64_t *values, uint64_t count, uint64_t seed) {
    for (uint64_t i = 0; i < count; ++i) values[i] = seed = module_add(seed * 0x5851f42d4c957f2d, i);
}

/* Only from the variables of the thread */
PUBLIC uint64_t module_tick(void) {
    filled += 2;
    empty[filled % 5] += filled;
    aligned = aligned * 3 + misaligned();
    ++module_thread;
    uint64_t sum = filled * 1000003 + aligned;
    for (int i = 0; i < 5; ++i) sum = sum * 31 + empty[i];
    return sum;
}

PUBLIC uint64_t module_replaced(uint64_t value) { return value + 1; }

#ifdef GUEST
__asm__(".globl module_absolute\n.set module_absolute, 0x123456789\n");
#endif
