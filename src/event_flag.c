/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * libkernel event flags (create, delete, set, wait).
 *
 * Adapted from gr2_pc by HayatoG, port/src/runtime_tlg.c at commit a2e69a1
 * (https://github.com/HayatoG/gr2_pc, GPL-2.0-or-later). Changes: only the four functions this game
 * imports, no dependency on the PC runtime, lookup by NID; a deleted flag is freed by its last waiter.
 */
#define _GNU_SOURCE
#include "victory_imports.h"
#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <time.h>

#define KERR(n) ((int32_t)(UINT32_C(0x80020000) | (n)))
enum { K_EPERM = 1, K_ESRCH = 3, K_ENOMEM = 12, K_EINVAL = 22, K_ETIMEDOUT = 60 };
enum { ATTR_VALID = 0x33, ATTR_MULTI = 0x20 };
enum { WAIT_AND = 1, WAIT_OR = 2, CLEAR_ALL = 0x10, CLEAR_PAT = 0x20 };
#define MAGIC UINT32_C(0x45564654)

struct VictoryEventFlag {
    uint32_t magic, attr;
    uint64_t bits;
    int waiters, deleted;
    pthread_mutex_t lock;
    pthread_cond_t cond;
};

static int valid(const VictoryEventFlag *f) { return f && f->magic == MAGIC && !f->deleted; }

static void destroy(VictoryEventFlag *f) {
    f->magic = 0;
    pthread_cond_destroy(&f->cond);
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
    pthread_cond_init(&f->cond, NULL);
    *out = f;
    return 0;
}

int32_t VICTORY_ABI ef_delete(VictoryEventFlag *f) {
    if (!valid(f)) return KERR(K_ESRCH);
    pthread_mutex_lock(&f->lock);
    f->deleted = 1;
    int busy = f->waiters;
    pthread_cond_broadcast(&f->cond);
    pthread_mutex_unlock(&f->lock);
    if (!busy) destroy(f); /* otherwise the last waiter does it */
    return 0;
}

int32_t VICTORY_ABI ef_set(VictoryEventFlag *f, uint64_t bits) {
    if (!valid(f)) return KERR(K_ESRCH);
    pthread_mutex_lock(&f->lock);
    f->bits |= bits;
    pthread_cond_broadcast(&f->cond);
    pthread_mutex_unlock(&f->lock);
    return 0;
}

static int match(uint64_t bits, uint64_t pattern, uint32_t mode) {
    return (mode & WAIT_AND) ? (bits & pattern) == pattern : (bits & pattern) != 0;
}

static int mode_ok(uint32_t mode) {
    uint32_t wait = mode & 3, clear = mode & 0x30;
    return (wait == WAIT_AND || wait == WAIT_OR) && clear != 0x30 && !(mode & ~UINT32_C(0x33));
}

int32_t VICTORY_ABI ef_wait(VictoryEventFlag *f, uint64_t pattern, uint32_t mode, uint64_t *result, uint32_t *timeout_us) {
    if (!valid(f)) return KERR(K_ESRCH);
    if (!pattern || !mode_ok(mode)) return KERR(K_EINVAL);
    pthread_mutex_lock(&f->lock);
    if (f->waiters && !(f->attr & ATTR_MULTI)) { pthread_mutex_unlock(&f->lock); return KERR(K_EPERM); }
    struct timespec start, deadline = {0, 0};
    clock_gettime(CLOCK_REALTIME, &start);
    if (timeout_us) {
        uint64_t ns = (uint64_t)start.tv_nsec + (uint64_t)*timeout_us * 1000;
        deadline.tv_sec = start.tv_sec + (time_t)(ns / 1000000000);
        deadline.tv_nsec = (long)(ns % 1000000000);
    }
    int32_t r = 0;
    ++f->waiters;
    while (!f->deleted && !match(f->bits, pattern, mode)) {
        int e = timeout_us ? pthread_cond_timedwait(&f->cond, &f->lock, &deadline) : pthread_cond_wait(&f->cond, &f->lock);
        if (e == ETIMEDOUT) {
            /* the bits may have arrived together with the time-out */
            if (!f->deleted && !match(f->bits, pattern, mode)) r = KERR(K_ETIMEDOUT);
            break;
        }
    }
    int last = --f->waiters == 0, deleted = f->deleted;
    if (deleted) {
        r = KERR(K_ESRCH);
    } else {
        if (result) *result = f->bits;
        if (!r) {
            if (mode & CLEAR_ALL) f->bits = 0;
            else if (mode & CLEAR_PAT) f->bits &= ~pattern;
        }
    }
    pthread_mutex_unlock(&f->lock);
    if (deleted && last) destroy(f);
    if (timeout_us) {
        struct timespec now;
        clock_gettime(CLOCK_REALTIME, &now);
        int64_t spent = (int64_t)(now.tv_sec - start.tv_sec) * 1000000 + (now.tv_nsec - start.tv_nsec) / 1000;
        if (spent < 0) spent = 0;
        *timeout_us = r == KERR(K_ETIMEDOUT) || spent >= (int64_t)*timeout_us ? 0 : (uint32_t)(*timeout_us - spent);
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
