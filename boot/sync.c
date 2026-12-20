/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "sync.h"
#include <errno.h>
#include <stddef.h>
#include <time.h>

static _Thread_local char mark;
static int mine(const SyncMutex *m) { return __atomic_load_n(&m->owner, __ATOMIC_RELAXED) == &mark; }
static void own(SyncMutex *m, unsigned depth) {
    m->depth = depth;
    __atomic_store_n(&m->owner, depth ? &mark : NULL, __ATOMIC_RELAXED);
}

int sync_mutexattr_init(SyncMutexAttr *attr) { attr->type = PTHREAD_MUTEX_NORMAL; return 0; }
int sync_mutexattr_settype(SyncMutexAttr *attr, int type) { attr->type = type; return 0; }
int sync_mutexattr_destroy(SyncMutexAttr *attr) { (void)attr; return 0; }
int sync_mutex_init(SyncMutex *m, const SyncMutexAttr *attr) {
    m->type = attr ? attr->type : PTHREAD_MUTEX_NORMAL;
    m->depth = 0;
    m->owner = NULL;
    return pthread_mutex_init(&m->native, NULL);
}
int sync_mutex_destroy(SyncMutex *m) { return m->owner ? EBUSY : pthread_mutex_destroy(&m->native); }

int sync_mutex_lock(SyncMutex *m) {
    if (mine(m)) {
        if (m->type == PTHREAD_MUTEX_RECURSIVE) { ++m->depth; return 0; }
        if (m->type == PTHREAD_MUTEX_ERRORCHECK) return EDEADLK;
    }
    const int error = pthread_mutex_lock(&m->native);
    if (!error) own(m, 1);
    return error;
}
int sync_mutex_trylock(SyncMutex *m) {
    if (mine(m)) {
        if (m->type != PTHREAD_MUTEX_RECURSIVE) return EBUSY;
        ++m->depth;
        return 0;
    }
    const int error = pthread_mutex_trylock(&m->native);
    if (!error) own(m, 1);
    return error;
}
/* It looks again ten times in each millisecond. The game does not import the function that needs this. */
int sync_mutex_timedlock(SyncMutex *m, const struct timespec *end) {
    if (mine(m) && m->type == PTHREAD_MUTEX_ERRORCHECK) return EDEADLK;
    for (;;) {
        const int error = sync_mutex_trylock(m);
        if (error != EBUSY) return error;
        struct timespec now;
        clock_gettime(CLOCK_REALTIME, &now);
        if (now.tv_sec > end->tv_sec || (now.tv_sec == end->tv_sec && now.tv_nsec >= end->tv_nsec)) return ETIMEDOUT;
        nanosleep(&(struct timespec){0, 100000}, NULL);
    }
}
int sync_mutex_unlock(SyncMutex *m) {
    if (!mine(m)) return EPERM;
    if (m->depth > 1) { --m->depth; return 0; }
    own(m, 0);
    return pthread_mutex_unlock(&m->native);
}

static int wait(pthread_cond_t *c, SyncMutex *m, const struct timespec *end) {
    if (!mine(m)) return EPERM;
    const unsigned depth = m->depth;
    own(m, 0);
    const int error = end ? pthread_cond_timedwait(c, &m->native, end) : pthread_cond_wait(c, &m->native);
    own(m, depth);
    return error;
}
int sync_cond_wait(pthread_cond_t *c, SyncMutex *m) { return wait(c, m, NULL); }
int sync_cond_timedwait(pthread_cond_t *c, SyncMutex *m, const struct timespec *end) { return wait(c, m, end); }
