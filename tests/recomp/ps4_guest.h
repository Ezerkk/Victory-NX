/* SPDX-License-Identifier: GPL-2.0-or-later
 * A program and a module written for test_ps4.c. They are built twice: for x86-64, to be put in the PS4's format
 * (make_ps4.py) and translated, and as they are, to know what the answers should be. */
#ifndef PS4_GUEST_H
#define PS4_GUEST_H
#include <stdint.h>
#ifdef GUEST
#define HOST
#define PUBLIC __attribute__((visibility("default")))
#else
#include "x64image.h"
#define HOST X64_NATIVE
#define PUBLIC
#endif

/* What the system has: test_ps4.c */
uint64_t HOST host_add8(uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t e, uint64_t f, uint64_t g, uint64_t h);
double HOST host_mix(int a, double b, float c, int64_t d, double e, uint8_t f);
float HOST host_half(float value);
void HOST host_sort(uint64_t *values, uint64_t count, int HOST (*compare)(const uint64_t *, const uint64_t *));
#ifndef HOST_SIDE
int HOST host_format(char *text, uint64_t size, const char *format, ...);
#endif
uint64_t HOST host_absent(void); /* no one has this one */
extern uint64_t host_values[4];

/* What the module has */
enum { CHECK_ABSENT = 100 };
typedef uint64_t (*Operation)(uint64_t, uint64_t);
uint64_t module_start(uint64_t size, const void *arguments);
uint64_t module_add(uint64_t a, uint64_t b);
double module_float(double a, float b);
void module_fill(uint64_t *values, uint64_t count, uint64_t seed);
uint64_t module_tick(void);
uint64_t module_replaced(uint64_t value);
extern const Operation module_operations[3];
extern uint64_t module_values[8];
extern _Thread_local uint64_t module_thread;
uint64_t guest_start(uint64_t check, uint64_t seed);
#endif
