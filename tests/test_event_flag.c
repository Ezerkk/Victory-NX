/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include "check.h"
#include "../src/victory_imports.h"
#include <pthread.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define E(n) ((int32_t)(0x80020000u | (n)))
enum { AND = 1, OR = 2, CLEAR_ALL = 0x10, CLEAR_PAT = 0x20, MULTI = 0x20 };
typedef struct { VictoryEventFlag *f; uint64_t pattern, result; uint32_t mode; int32_t ret; } Waiter;
static void *wait_thread(void *p) { Waiter *w = p; w->ret = ef_wait(w->f, w->pattern, w->mode, &w->result, NULL); return NULL; }
static long now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000 + t.tv_nsec / 1000000; }

int main(void) {
    TEST_TIMEOUT(20); /* a lost wake-up fails the test instead of hanging it */
    VictoryEventFlag *f = NULL; uint64_t r = 0;
    /* bad arguments */
    CHECK_EQ(ef_create(NULL, "a", MULTI, 0, NULL), E(22));
    CHECK_EQ(ef_create(&f, "a", 0x100, 0, NULL), E(22));
    CHECK_EQ(ef_set(NULL, 1), E(3)); CHECK_EQ(ef_wait(NULL, 1, OR, NULL, NULL), E(3)); CHECK_EQ(ef_delete(NULL), E(3));
    /* the call the game makes: "sp_event", multi, no bits */
    CHECK_EQ(ef_create(&f, "sp_event", MULTI, 0, NULL), 0); CHECK(f);
    CHECK_EQ(ef_wait(f, 0, OR, NULL, NULL), E(22)); CHECK_EQ(ef_wait(f, 1, 3, NULL, NULL), E(22));
    CHECK_EQ(ef_wait(f, 1, OR | CLEAR_ALL | CLEAR_PAT, NULL, NULL), E(22));
    /* bits already set: OR, AND, clearing only the pattern, clearing everything */
    CHECK_EQ(ef_set(f, 0x7), 0);
    CHECK_EQ(ef_wait(f, 0x9, OR, &r, NULL), 0); CHECK_EQ(r, 7);
    CHECK_EQ(ef_wait(f, 0x3, AND | CLEAR_PAT, &r, NULL), 0); CHECK_EQ(r, 7);
    CHECK_EQ(ef_wait(f, 0x4, AND | CLEAR_ALL, &r, NULL), 0); CHECK_EQ(r, 4);
    /* time-out: returns on time and leaves no time remaining */
    uint32_t us = 50000; long t = now_ms();
    CHECK_EQ(ef_wait(f, 1, OR, &r, &us), E(60)); CHECK_EQ(us, 0); t = now_ms() - t; CHECK(t >= 40 && t < 2000);
    CHECK_EQ(r, 0);
    /* AND waits for every bit; two waiters wake together */
    Waiter a = {f, 0x3, 0, AND, -1}, b = {f, 0x1, 0, OR, -1}; pthread_t ta, tb;
    pthread_create(&ta, NULL, wait_thread, &a); pthread_create(&tb, NULL, wait_thread, &b);
    usleep(30000); ef_set(f, 1); pthread_join(tb, NULL); CHECK_EQ(b.ret, 0); CHECK_EQ(a.ret, -1);
    ef_set(f, 2); pthread_join(ta, NULL); CHECK_EQ(a.ret, 0); CHECK_EQ(a.result, 3);
    /* deleting wakes a blocked thread with an error */
    Waiter d = {f, 0x100, 0, OR, -1}; pthread_create(&ta, NULL, wait_thread, &d); usleep(30000);
    CHECK_EQ(ef_delete(f), 0); pthread_join(ta, NULL); CHECK_EQ(d.ret, E(3));
    /* a single-waiter flag refuses the second thread */
    CHECK_EQ(ef_create(&f, NULL, 0x10, 0, NULL), 0);
    Waiter s = {f, 1, 0, OR, -1}; pthread_create(&ta, NULL, wait_thread, &s); usleep(30000);
    CHECK_EQ(ef_wait(f, 1, OR, NULL, NULL), E(1)); ef_set(f, 1); pthread_join(ta, NULL); CHECK_EQ(s.ret, 0);
    CHECK_EQ(ef_delete(f), 0);
    puts("event_flag: ok"); return 0;
}
