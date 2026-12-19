/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef VICTORY_CHECK_H
#define VICTORY_CHECK_H
#include <stdio.h>
#include <stdlib.h>
#define CHECK_EQ(got, want) do { long long g_ = (long long)(got), w_ = (long long)(want); \
    if (g_ != w_) { printf("%s:%d: %s = %#llx, esperado %#llx\n", __FILE__, __LINE__, #got, (unsigned long long)g_, \
                           (unsigned long long)w_); exit(1); } } while (0)
#define CHECK(cond) CHECK_EQ(!!(cond), 1)
#endif
