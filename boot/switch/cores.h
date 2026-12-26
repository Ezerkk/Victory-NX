/* SPDX-License-Identifier: GPL-2.0-or-later
 * Which cores each thread may use. Three threads of the game work most of a frame, one waiting for the other. A thread that
 * comes first (sound, files) takes the core of one of them, and the system does not look for another core for who lost it
 * unless one is empty: in the fights the first thread was 2.4 ms by frame ready and without a core (26/12/2026). So each of the
 * busiest gets a core that only the ones that come after it may use, while it is not working. The last core, which the
 * system uses too, is for the ones that come before. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { USUAL_PRIORITY = 0x3b, AHEAD_PRIORITY = 0x3a };
typedef struct {
    uint64_t busy;   /* what it worked, of `passed` */
    int32_t usual;   /* its priority at the start: a lower number comes first */
    int32_t now;     /* the one to have: comes out of here, as the next ones */
    uint32_t cores;  /* the ones it may use. 0: nothing decided yet */
    bool own;        /* does it have one for itself? */
} Share;

static inline void share_cores(Share *threads, int count, uint64_t passed, uint32_t allowed) {
    const int most = __builtin_popcount(allowed) - 1;
    uint32_t taken = 0;
    int owners = 0;
    for (int i = 0; i < count; ++i) { /* who has one keeps it while it works enough */
        Share *t = &threads[i];
        if (t->own && owners < most && t->busy > passed / 5 && (t->cores & allowed) == t->cores) taken |= t->cores, ++owners;
        else t->own = false;
    }
    while (owners < most) {
        Share *next = 0;
        for (int i = 0; i < count; ++i)
            if (!threads[i].own && threads[i].usual == USUAL_PRIORITY && threads[i].busy > passed / 3 && (!next || threads[i].busy > next->busy)) next = &threads[i];
        if (!next) break;
        const uint32_t left = allowed & ~taken;
        next->own = true;
        next->cores = left & -left;
        taken |= next->cores;
        ++owners;
    }
    for (int i = 0; i < count; ++i) {
        Share *t = &threads[i];
        if (t->usual != USUAL_PRIORITY) t->now = t->usual;
        else if (t->busy > passed / 5) t->now = AHEAD_PRIORITY;
        else if (t->busy < passed / 20 || !t->now) t->now = USUAL_PRIORITY; /* in between, as it is */
        if (!t->own) t->cores = t->now < USUAL_PRIORITY ? allowed & ~taken : allowed;
    }
}
