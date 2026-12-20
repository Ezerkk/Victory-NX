/* SPDX-License-Identifier: GPL-2.0-or-later
 * The program's memory is memory on demand: pages get something behind them when they are first used */
#include "../boot.h"
#include "../../switch/demand.h"

void *host_reserve(size_t size) { return demand_reserve(size); }
bool host_commit(void *start, size_t size) { (void)start; (void)size; return true; }
void host_forget(void *start, size_t size) {
    /* Whole chunks go back to the system. The ends are in chunks that others may be using: there, zeros. */
    const uintptr_t from = (uintptr_t)start, to = from + size;
    const uintptr_t first = (from + DEMAND_CHUNK - 1) & ~(uintptr_t)(DEMAND_CHUNK - 1), last = to & ~(uintptr_t)(DEMAND_CHUNK - 1);
    if (first >= last) { memset(start, 0, size); return; }
    memset(start, 0, first - from);
    if (!demand_release((void *)first, last - first)) memset((void *)first, 0, last - first);
    memset((void *)last, 0, to - last);
}
