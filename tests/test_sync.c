/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "../boot/sync.h"
#include "check.h"
#include <errno.h>
#include <time.h>
#include <unistd.h>

static SyncMutex normal = SYNC_MUTEX(PTHREAD_MUTEX_NORMAL), strict = SYNC_MUTEX(PTHREAD_MUTEX_ERRORCHECK), many = SYNC_MUTEX(PTHREAD_MUTEX_RECURSIVE);
static pthread_cond_t turn = PTHREAD_COND_INITIALIZER;
static int total, waiting;

static struct timespec after(long nanoseconds) {
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    t.tv_nsec += nanoseconds;
    if (t.tv_nsec >= 1000000000) { ++t.tv_sec; t.tv_nsec -= 1000000000; }
    return t;
}
static void *add(void *unused) {
    (void)unused;
    for (int i = 0; i < 20000; ++i) { sync_mutex_lock(&normal); ++total; sync_mutex_unlock(&normal); }
    return NULL;
}
static void *other(void *held) { /* of a mutex that another thread holds */
    const struct timespec end = after(20000000);
    const int wrong = (sync_mutex_trylock(held) != EBUSY) | (sync_mutex_unlock(held) != EPERM) << 1 | (sync_mutex_timedlock(held, &end) != ETIMEDOUT) << 2;
    return (void *)(size_t)wrong;
}
static void *waits(void *unused) {
    (void)unused;
    sync_mutex_lock(&many);
    sync_mutex_lock(&many);
    waiting = 1;
    while (waiting != 2) sync_cond_wait(&turn, &many); /* gives it up even if it was locked twice */
    const int wrong = sync_mutex_unlock(&many) | sync_mutex_unlock(&many);
    return (void *)(size_t)wrong;
}

int main(void) {
    TEST_TIMEOUT(60);
    pthread_t threads[4];
    void *wrong;
    total = waiting = 0;
    for (int i = 0; i < 4; ++i) CHECK_EQ(pthread_create(&threads[i], NULL, add, NULL), 0);
    for (int i = 0; i < 4; ++i) pthread_join(threads[i], NULL);
    CHECK_EQ(total, 80000);

    CHECK_EQ(sync_mutex_lock(&strict), 0);
    CHECK_EQ(sync_mutex_lock(&strict), EDEADLK);
    CHECK_EQ(sync_mutex_trylock(&strict), EBUSY);
    CHECK_EQ(pthread_create(&threads[0], NULL, other, &strict), 0);
    pthread_join(threads[0], &wrong);
    CHECK_EQ((size_t)wrong, 0);
    CHECK_EQ(sync_mutex_unlock(&strict), 0);
    CHECK_EQ(sync_mutex_unlock(&strict), EPERM);
    const struct timespec end = after(1000000), late = after(20000000);
    CHECK_EQ(sync_mutex_timedlock(&strict, &end), 0);
    CHECK_EQ(sync_cond_timedwait(&turn, &strict, &late), ETIMEDOUT);
    CHECK_EQ(sync_mutex_unlock(&strict), 0);
    CHECK_EQ(sync_cond_wait(&turn, &strict), EPERM);

    CHECK_EQ(pthread_create(&threads[0], NULL, waits, NULL), 0);
    for (int ready = 0; !ready;) {
        CHECK_EQ(sync_mutex_lock(&many), 0);
        if ((ready = waiting == 1)) { waiting = 2; pthread_cond_signal(&turn); }
        CHECK_EQ(sync_mutex_unlock(&many), 0);
    }
    pthread_join(threads[0], &wrong);
    CHECK_EQ((size_t)wrong, 0);
    printf("mutex: ok\n");
    return 0;
}
