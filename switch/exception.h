/* SPDX-License-Identifier: GPL-2.0-or-later
 * Faults of the program, as the kernel hands them to demand_entry.S. Memory on demand takes its own. */
#ifndef VICTORY_EXCEPTION_H
#define VICTORY_EXCEPTION_H
#include <stdbool.h>
#include <stdint.h>

/* Where the thread goes on from, if it does, is what is here when the handler ends */
typedef struct {
    uint64_t x[9], lr, sp, pc;
    uint32_t pstate, afsr0, afsr1, esr;
    uint64_t far;
} ExceptionInfo;

/* Gets the faults that are not of memory on demand, on a small stack and with the thread stopped. True: go on, from
 * info->pc. NULL or false: the system closes the program. */
extern bool (*volatile exception_handler)(ExceptionInfo *info);
#endif
