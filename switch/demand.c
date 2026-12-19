/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "demand.h"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

enum { REGIONS = 32, BLOCKS = 2048, SLOTS = 16 };

typedef struct { uintptr_t base; size_t size; void **chunks; /* the memory behind each one, or NULL */ } Region;
/* The kernel uses large pages only when the memory is aligned too. Aligned blocks of one chunk would leave a
 * hole as large before each, so they come in groups, or alone when there is no room for a group. */
typedef struct { char *memory; uint32_t used, slots; } Block;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static Region regions[REGIONS];
static unsigned region_count, block_count;
static Block blocks[BLOCKS];
static DemandStats stats;

static void *chunk_alloc(void) {
    for (unsigned i = 0; i < block_count; ++i) {
        uint32_t empty = ~blocks[i].used & ((1u << blocks[i].slots) - 1);
        if (!empty) continue;
        unsigned slot = (unsigned)__builtin_ctz(empty);
        blocks[i].used |= 1u << slot;
        return blocks[i].memory + slot * DEMAND_CHUNK;
    }
    if (block_count == BLOCKS) return NULL;
    uint32_t slots = SLOTS;
    char *memory = demand_system_alloc(slots * DEMAND_CHUNK);
    if (!memory) memory = demand_system_alloc((slots = 1) * DEMAND_CHUNK);
    if (memory) blocks[block_count++] = (Block){memory, 1, slots};
    return memory;
}

static void chunk_free(void *chunk) {
    for (unsigned i = 0; i < block_count; ++i) {
        size_t offset = (uintptr_t)chunk - (uintptr_t)blocks[i].memory;
        if (offset >= blocks[i].slots * DEMAND_CHUNK) continue;
        blocks[i].used &= ~(1u << offset / DEMAND_CHUNK);
        if (!blocks[i].used) {
            demand_system_free(blocks[i].memory);
            blocks[i] = blocks[--block_count];
        }
        return;
    }
}

/* The region that holds the whole range */
static Region *find(uintptr_t start, size_t size) {
    for (unsigned i = 0; i < region_count; ++i) {
        size_t offset = start - regions[i].base;
        if (offset < regions[i].size && size <= regions[i].size - offset) return &regions[i];
    }
    return NULL;
}

static bool give(Region *region, size_t index) {
    if (region->chunks[index]) return true; /* another thread got here first */
    void *chunk = chunk_alloc();
    if (!chunk) return false;
    memset(chunk, 0, DEMAND_CHUNK);
    if (!demand_system_map(region->base + index * DEMAND_CHUNK, chunk)) {
        chunk_free(chunk);
        return false;
    }
    region->chunks[index] = chunk;
    stats.committed += DEMAND_CHUNK;
    return true;
}

void *demand_reserve(size_t size) {
    if (!size || size > SIZE_MAX - DEMAND_CHUNK) return NULL;
    size = (size + DEMAND_CHUNK - 1) & ~(DEMAND_CHUNK - 1);
    void **chunks = calloc(size / DEMAND_CHUNK, sizeof *chunks);
    if (!chunks) return NULL;
    pthread_mutex_lock(&lock);
    void *base = region_count < REGIONS ? demand_system_reserve(size) : NULL;
    if (base) {
        regions[region_count++] = (Region){(uintptr_t)base, size, chunks};
        stats.reserved += size;
    }
    pthread_mutex_unlock(&lock);
    if (!base) free(chunks);
    return base;
}

bool demand_commit(const void *start, size_t size) {
    if (!size) return true;
    pthread_mutex_lock(&lock);
    Region *region = find((uintptr_t)start, size);
    bool good = region != NULL;
    if (region) {
        size_t offset = (uintptr_t)start - region->base;
        for (size_t i = offset / DEMAND_CHUNK; good && i <= (offset + size - 1) / DEMAND_CHUNK; ++i) good = give(region, i);
    }
    pthread_mutex_unlock(&lock);
    return good;
}

bool demand_release(void *start, size_t size) {
    if (!size) return true;
    pthread_mutex_lock(&lock);
    Region *region = find((uintptr_t)start, size);
    bool good = region != NULL;
    if (region) {
        size_t offset = (uintptr_t)start - region->base;
        size_t first = (offset + DEMAND_CHUNK - 1) / DEMAND_CHUNK, end = (offset + size) / DEMAND_CHUNK;
        for (size_t i = first; good && i < end; ++i) {
            void *chunk = region->chunks[i];
            if (!chunk) continue;
            good = demand_system_unmap(region->base + i * DEMAND_CHUNK, chunk);
            if (!good) break;
            region->chunks[i] = NULL;
            chunk_free(chunk);
            stats.committed -= DEMAND_CHUNK;
        }
    }
    pthread_mutex_unlock(&lock);
    return good;
}

bool demand_fault(uintptr_t address) {
    pthread_mutex_lock(&lock);
    Region *region = find(address, 1);
    bool good = region && give(region, (address - region->base) / DEMAND_CHUNK);
    stats.faults += good;
    pthread_mutex_unlock(&lock);
    return good;
}

DemandStats demand_stats(void) {
    pthread_mutex_lock(&lock);
    DemandStats now = stats;
    pthread_mutex_unlock(&lock);
    return now;
}
