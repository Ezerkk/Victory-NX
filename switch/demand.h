/* SPDX-License-Identifier: GPL-2.0-or-later
 * Memory on demand: the game reserves far more than it uses, so a reservation takes only addresses and each
 * 2 MiB of it gets real memory, zeroed, the first time something touches it.
 * The idea and the way the kernel is used come from switch/source/lazy_mem.c of OlympusPort, by KaueSantosOFC. */
#ifndef VICTORY_DEMAND_H
#define VICTORY_DEMAND_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DEMAND_CHUNK ((size_t)2 << 20)

/* Addresses for size bytes, aligned to DEMAND_CHUNK; NULL: none, or the loader does not allow it. They are
 * never given back (the process has 512 GiB of them), only the memory is. */
void *demand_reserve(size_t size);
/* Gives memory to a range now. Needed before the kernel uses it (files, other services): only accesses made by
 * the program itself are caught. False: outside a reservation or out of memory. */
bool demand_commit(const void *start, size_t size);
/* Takes the memory of the chunks wholly inside the range; they read as zero again. False: the kernel refused. */
bool demand_release(void *start, size_t size);
typedef struct { size_t reserved, committed; uint64_t faults; } DemandStats;
DemandStats demand_stats(void);
/* For the exception entry: true when the access can be tried again */
bool demand_fault(uintptr_t address);

/* What the system provides: demand_switch.c, or the test */
void *demand_system_reserve(size_t size);             /* aligned to DEMAND_CHUNK */
bool demand_system_map(uintptr_t at, void *chunk);    /* chunk cannot be touched while mapped */
bool demand_system_unmap(uintptr_t at, void *chunk);
void *demand_system_alloc(size_t size);               /* aligned to DEMAND_CHUNK */
void demand_system_free(void *block);
#endif
