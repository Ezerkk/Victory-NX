/* SPDX-License-Identifier: GPL-2.0-or-later
 * A fault during a test must become a failed test, not close the program: breaks on purpose, in the way that x86
 * code can break here (an indivisible operation on an address that is not a multiple of its size). */
#include "../tests/check.h"
#include <setjmp.h>
#include <stdint.h>
#include <string.h>

extern void (*volatile test_on_crash)(const char *what);
void test_note(const char *format, ...) __attribute__((format(printf, 1, 2)));
static jmp_buf back;
static char message[128];
static void crashed(const char *what) {
    snprintf(message, sizeof message, "%s", what);
    longjmp(back, 1);
}

int test_crash(void) {
    static uint64_t values[2];
    for (volatile int i = 0; i < 2; ++i) { /* twice: the first must leave nothing behind */
        message[0] = 0;
        test_on_crash = crashed;
        if (setjmp(back) == 0) {
            uint64_t value;
            __asm__ volatile("ldaxr %0, [%1]\n\tclrex" : "=&r"(value) : "r"((uintptr_t)values + 1) : "memory");
        }
        test_on_crash = NULL;
        CHECK(strstr(message, "desalinhado") != NULL);
    }
    test_note("%s", message);
    return 0;
}
