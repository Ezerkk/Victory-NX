/* SPDX-License-Identifier: GPL-2.0-or-later
 * A failed check ends the test: the process on the PC, only that test on the Switch, where all of them
 * run inside one program (switch/main.c). */
#ifndef VICTORY_CHECK_H
#define VICTORY_CHECK_H
#include <stdio.h>
#include <stdlib.h>
#ifdef __SWITCH__
_Noreturn void check_failed(const char *file, int line, const char *what, long long got, long long want);
#define TEST_TIMEOUT(seconds) ((void)0) /* switch/main.c watches the time */
#else
#define check_failed(file, line, what, got, want) \
    (printf("%s:%d: %s = %#llx, esperado %#llx\n", file, line, what, (unsigned long long)(got), \
            (unsigned long long)(want)), exit(1))
#ifdef _WIN32
#define TEST_TIMEOUT(seconds) ((void)0) /* no alarm(); tests/run.sh also watches the time */
#else
#define TEST_TIMEOUT(seconds) alarm(seconds)
#endif
#endif
#define CHECK_EQ(got, want) do { long long g_ = (long long)(got), w_ = (long long)(want); \
    if (g_ != w_) check_failed(__FILE__, __LINE__, #got, g_, w_); } while (0)
#define CHECK(cond) CHECK_EQ(!!(cond), 1)
#endif
