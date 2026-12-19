/* SPDX-License-Identifier: GPL-2.0-or-later
 * The bookkeeping of switch/demand.c over a pretend kernel. The real one is tested on the console, by
 * switch/test_demand.c. */
#include "check.h"
#include "../switch/demand.h"
#include <pthread.h>
#include <string.h>

#define C DEMAND_CHUNK
enum { MAPS = 256 };
static struct { uintptr_t at; char *chunk; } maps[MAPS];
static unsigned mapped, allocated;      /* chunks */
static unsigned budget = 40;            /* chunks the pretend heap has */
static bool refuse_map, refuse_unmap, refuse_reserve;
static uintptr_t next_address = (uintptr_t)1 << 40;
static struct { char *aligned, *raw; unsigned chunks; } heap[64];

void *demand_system_reserve(size_t size) {
    if (refuse_reserve) return NULL;
    uintptr_t at = next_address; next_address += size + C; return (void *)at;
}
bool demand_system_map(uintptr_t at, void *chunk) {
    if (refuse_map) return false;
    CHECK_EQ(at % C, 0); CHECK_EQ((uintptr_t)chunk % C, 0); CHECK(mapped < MAPS);
    for (unsigned i = 0; i < mapped; ++i) { CHECK(maps[i].at != at); CHECK(maps[i].chunk != chunk); }
    for (size_t i = 0; i < C; i += 4096) CHECK_EQ(((char *)chunk)[i], 0);
    memset(chunk, 0x5a, C); /* what the program would leave in it */
    maps[mapped].at = at; maps[mapped++].chunk = chunk; return true;
}
bool demand_system_unmap(uintptr_t at, void *chunk) {
    if (refuse_unmap) return false;
    unsigned i = 0; while (i < mapped && maps[i].at != at) ++i;
    CHECK(i < mapped); CHECK(maps[i].chunk == chunk); maps[i] = maps[--mapped]; return true;
}
void *demand_system_alloc(size_t size) {
    unsigned chunks = (unsigned)(size / C), i = 0;
    if (allocated + chunks > budget) return NULL;
    while (i < 64 && heap[i].raw) ++i;
    CHECK(i < 64);
    heap[i].raw = malloc(size + C); CHECK(heap[i].raw != NULL);
    heap[i].aligned = heap[i].raw + (C - (uintptr_t)heap[i].raw % C) % C; heap[i].chunks = chunks; allocated += chunks;
    return heap[i].aligned;
}
void demand_system_free(void *block) {
    unsigned i = 0; while (i < 64 && heap[i].aligned != block) ++i;
    CHECK(i < 64); allocated -= heap[i].chunks; free(heap[i].raw); heap[i].raw = heap[i].aligned = NULL;
}

static char *shared;
static void *touch(void *unused) {
    for (int i = 0; i < 30; ++i) CHECK(demand_fault((uintptr_t)shared + (size_t)i * C + 100));
    return unused;
}

int main(void) {
    CHECK(!demand_reserve(0)); CHECK(!demand_reserve(SIZE_MAX));
    refuse_reserve = true; CHECK(!demand_reserve(C)); refuse_reserve = false;
    char *a = demand_reserve(100 * C - 5), *b = demand_reserve(1); /* rounded up */
    CHECK(a && b); CHECK_EQ(demand_stats().reserved, 101 * C); CHECK_EQ(mapped, 0); CHECK_EQ(allocated, 0);

    /* one access, the same one again, and accesses outside */
    CHECK(demand_fault((uintptr_t)a + 3 * C + 7)); CHECK_EQ(mapped, 1); CHECK_EQ(maps[0].at, (uintptr_t)a + 3 * C);
    CHECK(demand_fault((uintptr_t)a + 3 * C)); CHECK_EQ(mapped, 1); CHECK_EQ(demand_stats().faults, 2);
    CHECK(!demand_fault((uintptr_t)a - 1)); CHECK(!demand_fault((uintptr_t)a + 100 * C)); CHECK(!demand_fault(0));
    CHECK_EQ(demand_stats().faults, 2); CHECK_EQ(mapped, 1);

    /* ranges: every chunk they touch, and nothing when they leave the reservation */
    CHECK(demand_commit(a + 10 * C - 1, 2)); CHECK_EQ(mapped, 3);
    CHECK(demand_commit(a + 10 * C, C)); CHECK_EQ(mapped, 3); CHECK(demand_commit(a, 0)); CHECK(demand_commit(b, C));
    CHECK_EQ(mapped, 4); CHECK(!demand_commit(a + 99 * C, C + 1)); CHECK(!demand_commit(a, SIZE_MAX)); CHECK_EQ(mapped, 4);

    /* release: only whole chunks; the last one of a block frees it; what comes back is zero (checked in map) */
    CHECK(demand_release(a + 3 * C + 1, C)); CHECK_EQ(mapped, 4);
    CHECK(demand_release(a, 4 * C)); CHECK_EQ(mapped, 3); CHECK(demand_fault((uintptr_t)a + 3 * C)); CHECK_EQ(mapped, 4);
    refuse_unmap = true; CHECK(!demand_release(a, 100 * C)); refuse_unmap = false; CHECK_EQ(demand_stats().committed, 4 * C);
    CHECK(demand_release(a, 100 * C)); CHECK(demand_release(b, C)); CHECK(!demand_release(a - 1, C));
    CHECK_EQ(mapped, 0); CHECK_EQ(allocated, 0); CHECK_EQ(demand_stats().committed, 0);

    /* out of memory: two groups and the eight chunks left one by one; then it fails and recovers */
    CHECK(!demand_commit(a, 41 * C)); CHECK_EQ(mapped, 40); CHECK_EQ(demand_stats().committed, 40 * C);
    CHECK(!demand_fault((uintptr_t)a + 50 * C)); CHECK(demand_release(a + 39 * C, C)); CHECK(demand_fault((uintptr_t)a + 50 * C));
    CHECK(demand_release(a, 100 * C)); CHECK_EQ(allocated, 0);
    refuse_map = true; CHECK(!demand_fault((uintptr_t)a)); refuse_map = false; CHECK_EQ(allocated, 0); CHECK_EQ(mapped, 0);

    /* threads touching the same chunks (a second map of one fails in map) */
    pthread_t threads[4]; shared = a;
    for (int i = 0; i < 4; ++i) CHECK_EQ(pthread_create(&threads[i], NULL, touch, NULL), 0);
    for (int i = 0; i < 4; ++i) pthread_join(threads[i], NULL);
    CHECK_EQ(mapped, 30); CHECK(demand_release(a, 100 * C)); CHECK_EQ(allocated, 0);
    puts("demand: ok"); return 0;
}
