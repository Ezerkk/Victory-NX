/* SPDX-License-Identifier: GPL-2.0-or-later
 * The program's memory. The PS4 has two kinds: direct, which the program takes in pieces and then maps, and flexible,
 * which is taken when it is mapped. Here each kind is one range of addresses, and a piece is always at the same place in
 * it: mapping again, or twice, gives the same memory, as there. The rules and the errors follow runtime_memory.c of PS4
 * Core, by HayatoG, which needs a system that can map the same memory in many places. */
#include "boot.h"
#include "pages.h"
#include "runtime.h"
#include <inttypes.h>
#include <pthread.h>

#define INVALID ((int32_t)0x80020016)
#define NO_MEMORY ((int32_t)0x8002000c)
#define NO_SPACE ((int32_t)0x80020023)
#define MIB(number) ((uint64_t)(number) << 20)
#define DIRECT_SIZE MIB(5056) /* what a program has on the PS4. Only what it uses takes memory here. */
#define FLEXIBLE_SIZE MIB(448)
#define PAGE UINT64_C(0x4000)
#define ALIGNED_TO MIB(64) /* the ranges themselves: no piece can ask for more */
enum { VIDEO_ONLY = 3 }; /* the type of direct memory that the processor reads without a cache */
enum { FIXED = 0x10, ANONYMOUS = 0x1000, PROTECTIONS = 0x37 };

typedef struct { const char *name; uint64_t size, taken, most; uint8_t *base; uint64_t *used; /* a bit for each page */ } Range;
static uint64_t direct_used[DIRECT_SIZE / PAGE / 64], flexible_used[FLEXIBLE_SIZE / PAGE / 64];
static uint64_t direct_video[DIRECT_SIZE / PAGE / 64]; /* pages that only the video card reads well */
static uint64_t direct_commands[DIRECT_SIZE / PAGE / 64], direct_read[DIRECT_SIZE / PAGE / 64]; /* where the video card found commands, or something else */
static Range direct = {"direta", DIRECT_SIZE, 0, 0, NULL, direct_used};
static Range flexible = {"flexível", FLEXIBLE_SIZE, 0, 0, NULL, flexible_used};
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

static bool is_used(const Range *r, uint64_t page) { return pages_are(r->used, page, page + 1, true); }
static void mark(Range *r, uint64_t start, uint64_t size, bool used) {
    for (uint64_t page = start / PAGE; page < (start + size) / PAGE; ++page) {
        if (!pages_set(r->used, page, used)) continue;
        if (used) r->taken += PAGE;
        else r->taken -= PAGE;
    }
    if (r->taken > r->most) r->most = r->taken;
}
/* All the pages are in this state */
static bool all(const Range *r, uint64_t start, uint64_t size, bool used) {
    if (start > r->size || size > r->size - start) return false;
    return pages_are(r->used, start / PAGE, (start + size) / PAGE, used);
}
static bool ready(Range *r) {
    if (r->base) return true;
    uint8_t *base = host_reserve(r->size + ALIGNED_TO);
    if (base) __atomic_store_n(&r->base, (uint8_t *)(((uintptr_t)base + ALIGNED_TO - 1) & ~(uintptr_t)(ALIGNED_TO - 1)), __ATOMIC_RELEASE);
    return base != NULL;
}
/* The first place with `size` free bytes in [low, high), or UINT64_MAX */
static uint64_t take(Range *r, uint64_t low, uint64_t high, uint64_t size, uint64_t alignment) {
    uint64_t start = (low + alignment - 1) & ~(alignment - 1);
    for (uint64_t at = start; start < high && size <= high - start; at += PAGE) {
        if (at == start + size) {
            if (!ready(r) || !host_commit(r->base + start, size)) break;
            mark(r, start, size, true);
            return start;
        }
        if (is_used(r, at / PAGE)) at = start = (at + PAGE + alignment - 1) & ~(alignment - 1), at -= PAGE;
    }
    return UINT64_MAX;
}
static bool good_alignment(uint64_t alignment) { return alignment >= PAGE && !(alignment & (alignment - 1)); }

static ABI uint64_t direct_size(void) { return DIRECT_SIZE; }
static ABI int32_t direct_allocate(int64_t low, int64_t high, uint64_t size, uint64_t alignment, int type, int64_t *out) {
    if (!alignment) alignment = PAGE;
    if (!out || low < 0 || high < 0 || !size || size % PAGE || !good_alignment(alignment) || type < 0 || type > 10) return INVALID;
    pthread_mutex_lock(&lock);
    const uint64_t start = take(&direct, (uint64_t)low, (uint64_t)high < DIRECT_SIZE ? (uint64_t)high : DIRECT_SIZE, size, alignment);
    for (uint64_t page = start / PAGE; start != UINT64_MAX && page < (start + size) / PAGE; ++page) {
        const uint64_t bit = UINT64_C(1) << page % 64;
        __atomic_and_fetch(&direct_commands[page / 64], ~bit, __ATOMIC_RELAXED);
        __atomic_and_fetch(&direct_read[page / 64], ~bit, __ATOMIC_RELAXED);
        direct_video[page / 64] = type == VIDEO_ONLY ? direct_video[page / 64] | bit : direct_video[page / 64] & ~bit;
    }
    pthread_mutex_unlock(&lock);
    printf("memória direta: %" PRIu64 " KiB, tipo %d, %s\n", size >> 10, type, start == UINT64_MAX ? "não coube" : "ok");
    if (start == UINT64_MAX) return NO_SPACE;
    *out = (int64_t)start;
    return 0;
}
static ABI int32_t direct_map(void **address, uint64_t size, int protection, int flags, int64_t physical, uint64_t alignment) {
    if (!alignment) alignment = PAGE;
    if (!address || physical < 0 || (uint64_t)physical % PAGE || !size || size % PAGE || !good_alignment(alignment) ||
        protection & ~PROTECTIONS) return INVALID;
    pthread_mutex_lock(&lock);
    const bool exists = all(&direct, (uint64_t)physical, size, true);
    pthread_mutex_unlock(&lock);
    if (!exists) return INVALID;
    uint8_t *place = direct.base + physical;
    /* The address that the program asks for is only a wish, unless it says that it is fixed */
    if (flags & FIXED && *address != place) boot_stop("memória direta em um endereço fixo (%p)", *address);
    if ((uintptr_t)place % alignment) boot_stop("memória direta alinhada em %" PRIu64 " KiB", alignment >> 10);
    *address = place;
    return 0;
}
static ABI int32_t direct_release(uint64_t start, uint64_t size) {
    if (start % PAGE || size % PAGE) return INVALID;
    if (!size) return 0;
    pthread_mutex_lock(&lock);
    const bool exists = all(&direct, start, size, true);
    if (exists) {
        host_forget(direct.base + start, size);
        mark(&direct, start, size, false);
    }
    pthread_mutex_unlock(&lock);
    return exists ? 0 : INVALID;
}
static ABI int32_t flexible_map(void **address, uint64_t size, int protection, int flags) {
    if (!address || !size || size % PAGE || protection & ~PROTECTIONS) return INVALID;
    if (flags & FIXED) boot_stop("memória flexível em um endereço fixo (%p)", *address);
    pthread_mutex_lock(&lock);
    const uint64_t start = take(&flexible, 0, FLEXIBLE_SIZE, size, PAGE);
    pthread_mutex_unlock(&lock);
    if (start == UINT64_MAX) {
        printf("memória flexível: %" PRIu64 " KiB não couberam\n", size >> 10);
        return NO_MEMORY;
    }
    *address = flexible.base + start;
    return 0;
}
static ABI int32_t flexible_map_named(void **address, uint64_t size, int protection, int flags, const char *name) {
    (void)name;
    return flexible_map(address, size, protection, flags);
}
/* Of any kind. Direct memory keeps what it has until it is released. */
static ABI int32_t unmap(void *address, uint64_t size) {
    size = (size + PAGE - 1) & ~(PAGE - 1);
    if ((uintptr_t)address % PAGE || !size) return INVALID;
    const uint64_t start = (uintptr_t)address - (uintptr_t)flexible.base;
    pthread_mutex_lock(&lock);
    if (flexible.base && start < FLEXIBLE_SIZE && size <= FLEXIBLE_SIZE - start) {
        host_forget(address, size);
        mark(&flexible, start, size, false);
    }
    pthread_mutex_unlock(&lock);
    return 0;
}
/* As the C library uses it: memory without a file */
static ABI void *posix_map(void *address, uint64_t size, int protection, int flags, int file, int64_t offset) {
    const bool good = flags & ANONYMOUS && file == -1 && !offset;
    if (good && !flexible_map(&address, (size + PAGE - 1) & ~(PAGE - 1), protection, flags & FIXED)) return address;
    *runtime_errno() = good ? 12 : 19;
    return (void *)-1;
}
static ABI int32_t posix_unmap(void *address, uint64_t size) {
    if (!unmap(address, size)) return 0;
    *runtime_errno() = 22;
    return -1;
}
static ABI int32_t posix_sync(void *address, uint64_t size, int flags) { (void)address; (void)size; (void)flags; return 0; }

bool guest_memory_has(const void *start, size_t size) {
    const Range *const ranges[] = {&direct, &flexible};
    bool result = false;
    for (int i = 0; i < 2 && !result; ++i) { /* without the lock: the answer could already be old when it comes, with it too */
        const uint8_t *const base = __atomic_load_n(&ranges[i]->base, __ATOMIC_ACQUIRE);
        const uint64_t from = (uintptr_t)start - (uintptr_t)base, first = from & ~(PAGE - 1);
        if (!base || from >= ranges[i]->size || size > ranges[i]->size - from) continue;
        result = all(ranges[i], first, (from + size - first + PAGE - 1) & ~(PAGE - 1), true);
    }
    return result;
}
bool guest_memory_cached(const void *at) {
    if (!guest_memory_has(at, 1)) return false;
    const uint64_t page = ((uintptr_t)at - (uintptr_t)direct.base) / PAGE;
    pthread_mutex_lock(&lock);
    const bool video = direct.base && page < DIRECT_SIZE / PAGE && direct_video[page / 64] >> page % 64 & 1;
    pthread_mutex_unlock(&lock);
    return !video;
}
void guest_memory_card_reads(uint64_t address, uint64_t size, bool commands) {
    const uint64_t base = (uint64_t)(uintptr_t)__atomic_load_n(&direct.base, __ATOMIC_ACQUIRE), from = address - base;
    if (!base || !size || from >= DIRECT_SIZE || size > DIRECT_SIZE - from) return;
    uint64_t *const bits = commands ? direct_commands : direct_read;
    for (uint64_t page = from / PAGE; page <= (from + size - 1) / PAGE; ++page) {
        const uint64_t bit = UINT64_C(1) << page % 64;
        if (!(__atomic_load_n(&bits[page / 64], __ATOMIC_RELAXED) & bit)) __atomic_or_fetch(&bits[page / 64], bit, __ATOMIC_RELAXED);
    }
}
int guest_memory_kind(uint64_t address) {
    if (!guest_memory_has((const void *)(uintptr_t)address, 1)) return MEMORY_OTHER;
    const uint64_t base = (uint64_t)(uintptr_t)__atomic_load_n(&direct.base, __ATOMIC_ACQUIRE);
    if (!base || address - base >= DIRECT_SIZE) return MEMORY_FLEXIBLE;
    if (!guest_memory_cached((const void *)(uintptr_t)address)) return MEMORY_VIDEO;
    const uint64_t page = (address - base) / PAGE;
    if (pages_are(direct_commands, page, page + 1, true)) return MEMORY_COMMANDS;
    return pages_are(direct_read, page, page + 1, true) ? MEMORY_READ : MEMORY_DIRECT;
}
void guest_memory_report(void) {
    printf("memória usada de verdade: %zu MiB\n", host_used() >> 20);
    const Range *const ranges[] = {&direct, &flexible};
    for (int i = 0; i < 2; ++i)
        printf("memória %s: %" PRIu64 " MiB em uso, no máximo %" PRIu64 " de %" PRIu64 "\n", ranges[i]->name, ranges[i]->taken >> 20,
               ranges[i]->most >> 20, ranges[i]->size >> 20);
}

const GuestExport guest_memory_exports[] = {
    GUEST_EXPORT("sceKernelGetDirectMemorySize", direct_size), GUEST_EXPORT("sceKernelAllocateDirectMemory", direct_allocate),
    GUEST_EXPORT("sceKernelMapDirectMemory", direct_map), GUEST_EXPORT("sceKernelReleaseDirectMemory", direct_release),
    GUEST_EXPORT("sceKernelMapFlexibleMemory", flexible_map), GUEST_EXPORT("sceKernelMapNamedFlexibleMemory", flexible_map_named),
    GUEST_EXPORT("sceKernelMunmap", unmap), GUEST_EXPORT("munmap", posix_unmap), GUEST_EXPORT("mmap", posix_map),
    GUEST_EXPORT("msync", posix_sync), {NULL, NULL}};
uintptr_t runtime_memory_resolve(const char *name) { (void)name; return 0; } /* boot.c looks in the table first */
void runtime_memory_report(void) {}
