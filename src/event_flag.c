/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * libkernel event flags (create, delete, set, wait).
 *
 * Adapted from gr2_pc by HayatoG, port/src/runtime_tlg.c at commit a2e69a1
 * (https://github.com/HayatoG/gr2_pc, GPL-2.0-or-later). Changes: only the four functions this game
 * imports, no dependency on the PC runtime, lookup by NID; and who sets the bits also decides who gets them.
 *
 * The game keeps threads that help the first one: six of them wait in the same flag, and each time it sets the bit one has to
 * come. With a condition variable all six came, one after the other, each with the lock in its hands until it had a core, and
 * the first thread stopped at its next call if the lock was one of theirs. Now each one waits in a word of its own, which is
 * written by who sets the bits; only that one comes, and it does not need the lock again.
 */
#define _GNU_SOURCE
#include "victory_imports.h"
#include <pthread.h>
#include <stdlib.h>
#include <time.h>
#ifdef __SWITCH__
#include <switch.h>
#endif

#define KERR(n) ((int32_t)(UINT32_C(0x80020000) | (n)))
enum { K_EPERM = 1, K_ESRCH = 3, K_ENOMEM = 12, K_EINVAL = 22, K_ETIMEDOUT = 60 };
enum { ATTR_VALID = 0x33, ATTR_MULTI = 0x20 };
enum { WAIT_AND = 1, WAIT_OR = 2, CLEAR_ALL = 0x10, CLEAR_PAT = 0x20 };
#define MAGIC UINT32_C(0x45564654)

enum { WAITING, SET, DELETED, WOKEN_AFTER_UNLOCK = 32 };

typedef struct FlagWaiter {
    struct FlagWaiter *next;
    uint64_t pattern, result;
    uint32_t mode, state; /* state: in the stack of who waits, who may leave as soon as it is not WAITING */
} FlagWaiter;
struct VictoryEventFlag {
    uint32_t magic, attr;
    uint64_t bits;
    FlagWaiter *first; /* in the order they came */
    int timed;     /* how many may come back by themselves, and so need this to be here */
    pthread_mutex_t lock;
};

static uint64_t now_ns(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * 1000000000 + (uint64_t)now.tv_nsec;
}

/* sleep_in: until somebody wakes this address, unless the state already changed, or until `end` (0: no end). It may come back
 * for nothing. wake: the address may already be of something else, and then who is there comes back for nothing. */
#ifdef __SWITCH__
static void sleep_in(uint32_t *state, uint64_t end) {
    const uint64_t now = end ? now_ns() : 0;
    if (end && now >= end) return;
    if (envIsSyscallHinted(0x34) && envIsSyscallHinted(0x35)) svcWaitForAddress(state, ArbitrationType_WaitIfEqual, WAITING, end ? (s64)(end - now) : -1);
    else svcSleepThread(50000);
}
static void wake(uint32_t *state) {
    if (envIsSyscallHinted(0x34) && envIsSyscallHinted(0x35)) svcSignalToAddress(state, SignalType_Signal, 0, 1);
}
#else
static pthread_mutex_t sleep_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t woken = PTHREAD_COND_INITIALIZER;
static void sleep_in(uint32_t *state, uint64_t end) {
    const uint64_t now = end ? now_ns() : 0;
    if (end && now >= end) return;
    struct timespec until;
    clock_gettime(CLOCK_REALTIME, &until);
    const uint64_t ns = (uint64_t)until.tv_nsec + (end - now);
    until.tv_sec += (time_t)(ns / 1000000000);
    until.tv_nsec = (long)(ns % 1000000000);
    pthread_mutex_lock(&sleep_lock);
    if (__atomic_load_n(state, __ATOMIC_ACQUIRE) == WAITING) {
        if (end) pthread_cond_timedwait(&woken, &sleep_lock, &until);
        else pthread_cond_wait(&woken, &sleep_lock);
    }
    pthread_mutex_unlock(&sleep_lock);
}
static void wake(uint32_t *state) {
    (void)state;
    pthread_mutex_lock(&sleep_lock);
    pthread_cond_broadcast(&woken);
    pthread_mutex_unlock(&sleep_lock);
}
#endif

static int valid(const VictoryEventFlag *f) { return f && f->magic == MAGIC; }

static void destroy(VictoryEventFlag *f) {
    pthread_mutex_destroy(&f->lock);
    free(f);
}

int32_t VICTORY_ABI ef_create(VictoryEventFlag **out, const char *name, uint32_t attr, uint64_t init, const void *param) {
    (void)name; (void)param;
    if (!out || (attr & ~(uint32_t)ATTR_VALID)) return KERR(K_EINVAL);
    VictoryEventFlag *f = calloc(1, sizeof *f);
    if (!f) return KERR(K_ENOMEM);
    f->magic = MAGIC; f->attr = attr; f->bits = init;
    pthread_mutex_init(&f->lock, NULL);
    *out = f;
    return 0;
}

static int match(uint64_t bits, uint64_t pattern, uint32_t mode) {
    return (mode & WAIT_AND) ? (bits & pattern) == pattern : (bits & pattern) != 0;
}
/* With the lock: if the bits are the ones it wants, it takes them */
static int take(VictoryEventFlag *f, uint64_t pattern, uint32_t mode, uint64_t *result) {
    if (!match(f->bits, pattern, mode)) return 0;
    *result = f->bits;
    if (mode & CLEAR_ALL) f->bits = 0;
    else if (mode & CLEAR_PAT) f->bits &= ~pattern;
    return 1;
}

/* With the lock, which it gives back: tells the ones that can go, all of them if it is being deleted */
static void let_go(VictoryEventFlag *f, uint32_t state) {
    uint32_t *addresses[WOKEN_AFTER_UNLOCK];
    int count = 0;
    for (FlagWaiter **at = &f->first; *at;) {
        FlagWaiter *const w = *at;
        if (state == SET && !take(f, w->pattern, w->mode, &w->result)) { at = &w->next; continue; }
        *at = w->next;
        uint32_t *const address = &w->state;
        __atomic_store_n(address, state, __ATOMIC_RELEASE); /* from here on, `w` may be gone */
        if (count < WOKEN_AFTER_UNLOCK) addresses[count++] = address;
        else wake(address);
    }
    const int last = state == DELETED && !f->timed;
    pthread_mutex_unlock(&f->lock);
    if (last) destroy(f); /* otherwise the last one with a time-out does it */
    for (int i = 0; i < count; ++i) wake(addresses[i]);
}

int32_t VICTORY_ABI ef_delete(VictoryEventFlag *f) {
    if (!valid(f)) return KERR(K_ESRCH);
    pthread_mutex_lock(&f->lock);
    f->magic = 0;
    let_go(f, DELETED);
    return 0;
}

int32_t VICTORY_ABI ef_set(VictoryEventFlag *f, uint64_t bits) {
    if (!valid(f)) return KERR(K_ESRCH);
    __atomic_thread_fence(__ATOMIC_SEQ_CST); /* a call to the system orders all the memory on the PS4 */
    pthread_mutex_lock(&f->lock);
    f->bits |= bits;
    let_go(f, SET);
    return 0;
}

static int mode_ok(uint32_t mode) {
    uint32_t wait = mode & 3, clear = mode & 0x30;
    return (wait == WAIT_AND || wait == WAIT_OR) && clear != 0x30 && !(mode & ~UINT32_C(0x33));
}

int32_t VICTORY_ABI ef_wait(VictoryEventFlag *f, uint64_t pattern, uint32_t mode, uint64_t *result, uint32_t *timeout_us) {
    if (!valid(f)) return KERR(K_ESRCH);
    if (!pattern || !mode_ok(mode)) return KERR(K_EINVAL);
    const uint64_t start = timeout_us ? now_ns() : 0, end = timeout_us ? start + (uint64_t)*timeout_us * 1000 : 0;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    pthread_mutex_lock(&f->lock);
    if (f->first && !(f->attr & ATTR_MULTI)) { pthread_mutex_unlock(&f->lock); return KERR(K_EPERM); }
    FlagWaiter w = {.pattern = pattern, .mode = mode, .state = WAITING};
    uint32_t state = WAITING;
    if (take(f, pattern, mode, &w.result)) state = SET;
    else {
        FlagWaiter **last = &f->first;
        while (*last) last = &(*last)->next;
        *last = &w;
        f->timed += timeout_us != NULL;
    }
    pthread_mutex_unlock(&f->lock);
    if (state == WAITING) {
        while ((state = __atomic_load_n(&w.state, __ATOMIC_ACQUIRE)) == WAITING && (!end || now_ns() < end)) sleep_in(&w.state, end);
        if (timeout_us) {
            pthread_mutex_lock(&f->lock);
            state = w.state; /* the bits may have arrived together with the time-out */
            if (state == WAITING) {
                FlagWaiter **at = &f->first;
                while (*at != &w) at = &(*at)->next;
                *at = w.next;
                w.result = f->bits;
            }
            const int gone = --f->timed == 0 && f->magic != MAGIC;
            pthread_mutex_unlock(&f->lock);
            if (gone) destroy(f);
        }
    }
    if (result && state != DELETED) *result = w.result;
    const int32_t r = state == SET ? 0 : KERR(state == DELETED ? K_ESRCH : K_ETIMEDOUT);
    if (timeout_us) {
        const uint64_t spent = (now_ns() - start) / 1000;
        *timeout_us = state == WAITING || spent >= *timeout_us ? 0 : (uint32_t)(*timeout_us - spent);
    }
    return r;
}

const VictoryImport victory_event_flag_imports[] = {
    VICTORY_IMPORT("BpFoboUJoZU#libkernel", "sceKernelCreateEventFlag", ef_create),
    VICTORY_IMPORT("8mql9OcQnd4#libkernel", "sceKernelDeleteEventFlag", ef_delete),
    VICTORY_IMPORT("IOnSvHzqu6A#libkernel", "sceKernelSetEventFlag", ef_set),
    VICTORY_IMPORT("JTvBflhYazQ#libkernel", "sceKernelWaitEventFlag", ef_wait),
    {NULL, NULL, NULL},
};
