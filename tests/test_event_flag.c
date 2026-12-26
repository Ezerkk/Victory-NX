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

/* Six threads that help, as in the game: each time the bit is set one of them comes, and only one */
enum { HELPERS = 6, WORKS = 20001 };
static VictoryEventFlag *asked, *finished;
static int todo, done, came, stop, left_now; /* came: how many times somebody came back */
static void *help(void *p) {
    const int timed = *(const int *)p;
    for (;;) {
        uint32_t us = 200;
        uint64_t bits;
        const int32_t error = ef_wait(asked, 1, OR | CLEAR_PAT, &bits, timed ? &us : NULL);
        if (__atomic_load_n(&stop, __ATOMIC_ACQUIRE)) { __atomic_fetch_add(&left_now, 1, __ATOMIC_ACQ_REL); return NULL; }
        if (error && !(timed && error == E(60))) return p;
        if (!error) __atomic_fetch_add(&came, 1, __ATOMIC_RELAXED);
        for (int left = __atomic_load_n(&todo, __ATOMIC_ACQUIRE); left > 0;) {
            if (!__atomic_compare_exchange_n(&todo, &left, left - 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) continue;
            --left;
            if (__atomic_add_fetch(&done, 1, __ATOMIC_ACQ_REL) % 3 == 0) ef_set(finished, 2);
        }
    }
}
static void *once(void *p) { /* a time-out that ends more or less when the flag is deleted, or none */
    uint32_t us = *(const uint32_t *)p;
    const int32_t error = ef_wait(asked, 1, OR | CLEAR_PAT, NULL, us ? &us : NULL);
    return error == E(3) || (error == E(60) && *(const uint32_t *)p) ? NULL : p;
}
static int helpers(void) {
    pthread_t threads[HELPERS];
    CHECK_EQ(ef_create(&asked, "jobs", MULTI, 0, NULL), 0); CHECK_EQ(ef_create(&finished, "end", MULTI, 0, NULL), 0);
    int timed[HELPERS] = {0};
    for (int kind = 0; kind < 2; ++kind) { /* without time-outs, and with some that end while the bits arrive */
        todo = done = came = stop = left_now = 0;
        uint32_t none = 0; ef_wait(asked, 1, OR | CLEAR_ALL, NULL, &none); /* what was left of the turn before */
        for (int i = 0; i < HELPERS; ++i) { timed[i] = kind && i % 3; CHECK_EQ(pthread_create(&threads[i], NULL, help, &timed[i]), 0); }
        usleep(50000);
        CHECK_EQ(ef_set(asked, 1), 0); usleep(50000); CHECK_EQ(__atomic_load_n(&came, __ATOMIC_ACQUIRE), 1);
        const int works = kind ? WORKS / 3 : WORKS;
        long worst = 0; const long start = now_ms();
        for (int i = 0; i < works; i += 3) {
            __atomic_fetch_add(&todo, 3, __ATOMIC_ACQ_REL);
            const long before = now_ms();
            for (int k = 0; k < 3; ++k) CHECK_EQ(ef_set(asked, 1), 0);
            const long spent = now_ms() - before; if (spent > worst) worst = spent;
            uint64_t bits; CHECK_EQ(ef_wait(finished, 2, OR | CLEAR_ALL, &bits, NULL), 0);
            CHECK_EQ(__atomic_load_n(&done, __ATOMIC_ACQUIRE), i + 3);
        }
        printf("event_flag: %d trabalhos em %ld ms, avisar custou no pior %ld ms\n", done, now_ms() - start, worst);
        __atomic_store_n(&stop, 1, __ATOMIC_RELEASE);
        while (__atomic_load_n(&left_now, __ATOMIC_ACQUIRE) < HELPERS) { ef_set(asked, 1); usleep(100); }
        for (int i = 0; i < HELPERS; ++i) { void *bad; pthread_join(threads[i], &bad); CHECK(!bad); }
    }
    CHECK_EQ(ef_delete(finished), 0); CHECK_EQ(ef_delete(asked), 0);
    for (int turn = 0; turn < 20; ++turn) {
        uint32_t us[HELPERS];
        CHECK_EQ(ef_create(&asked, "jobs", MULTI, 0, NULL), 0);
        for (int i = 0; i < HELPERS; ++i) { us[i] = i % 3 ? 27000 + (uint32_t)i * 1000 : 0; CHECK_EQ(pthread_create(&threads[i], NULL, once, &us[i]), 0); }
        usleep(30000);
        CHECK_EQ(ef_delete(asked), 0);
        for (int i = 0; i < HELPERS; ++i) { void *bad; pthread_join(threads[i], &bad); CHECK(!bad); }
    }
    return 0;
}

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
    CHECK_EQ(helpers(), 0);
    puts("event_flag: ok"); return 0;
}
