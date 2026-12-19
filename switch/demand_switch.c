/* SPDX-License-Identifier: GPL-2.0-or-later
 * The kernel side of demand.c, after switch/source/lazy_mem.c of OlympusPort, by KaueSantosOFC: homebrew gets
 * no memory for svcMapPhysicalMemory, so pieces of the heap are mapped as if they were a module's data. */
#include "demand.h"
#include "exception.h"
#include <malloc.h>
#include <switch.h>

void *demand_system_reserve(size_t size) {
    if (envGetOwnProcessHandle() == INVALID_HANDLE) return NULL;
    virtmemLock();
    void *span = virtmemFindCodeMemory(size + DEMAND_CHUNK, 0x10000);
    if (span && !virtmemAddReservation(span, size + DEMAND_CHUNK)) span = NULL;
    virtmemUnlock();
    return span ? (void *)(((uintptr_t)span + DEMAND_CHUNK - 1) & ~(DEMAND_CHUNK - 1)) : NULL;
}

bool demand_system_map(uintptr_t at, void *chunk) {
    Handle self = envGetOwnProcessHandle();
    if (R_FAILED(svcMapProcessCodeMemory(self, at, (u64)chunk, DEMAND_CHUNK))) return false;
    if (R_SUCCEEDED(svcSetProcessMemoryPermission(self, at, DEMAND_CHUNK, Perm_Rw))) return true;
    svcUnmapProcessCodeMemory(self, at, (u64)chunk, DEMAND_CHUNK);
    return false;
}

bool demand_system_unmap(uintptr_t at, void *chunk) {
    return R_SUCCEEDED(svcUnmapProcessCodeMemory(envGetOwnProcessHandle(), at, (u64)chunk, DEMAND_CHUNK));
}

void *demand_system_alloc(size_t size) { return memalign(DEMAND_CHUNK, size); }
void demand_system_free(void *block) { free(block); }

bool (*volatile exception_handler)(ExceptionInfo *info);

/* Called by demand_entry.S; true: go back, to try the access again or to where exception_handler said */
bool demand_exception(u32 description, ExceptionInfo *info) {
    (void)description;
    if (!info) return false;
    u32 class = info->esr >> 26, status = info->esr & 0x3f;
    /* Only data accesses to a page that is not there. Any other fault in a reservation, such as an unaligned
     * atomic, would happen again for ever. */
    if ((class == 0x24 || class == 0x25) && (status & 0x3c) == 4 && demand_fault(info->far)) return true;
    bool (*other)(ExceptionInfo *) = exception_handler;
    return other && other(info);
}
