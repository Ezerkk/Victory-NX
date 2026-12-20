/* SPDX-License-Identifier: GPL-2.0-or-later
 * The Switch's pthread mutexes do not know who holds them: locking one twice in the same thread waits for ever, where
 * the PS4 gives an error, and there is no pthread_mutex_timedlock. These do, and PS4 Core uses them without knowing:
 * core_switch.h gives them the names of the usual ones. */
#ifndef VICTORY_SYNC_H
#define VICTORY_SYNC_H
#include <pthread.h>

typedef struct {
    pthread_mutex_t native;
    int type;       /* PTHREAD_MUTEX_... */
    unsigned depth;
    void *owner;    /* a mark of the thread. Only who holds the mutex writes it, so a thread always knows if it is its own. */
} SyncMutex;
typedef struct { int type; } SyncMutexAttr;
#define SYNC_MUTEX(type) {PTHREAD_MUTEX_INITIALIZER, type, 0, NULL}

int sync_mutexattr_init(SyncMutexAttr *attr);
int sync_mutexattr_settype(SyncMutexAttr *attr, int type);
int sync_mutexattr_destroy(SyncMutexAttr *attr);
int sync_mutex_init(SyncMutex *m, const SyncMutexAttr *attr);
int sync_mutex_destroy(SyncMutex *m);
int sync_mutex_lock(SyncMutex *m);
int sync_mutex_trylock(SyncMutex *m);
int sync_mutex_timedlock(SyncMutex *m, const struct timespec *end); /* CLOCK_REALTIME */
int sync_mutex_unlock(SyncMutex *m);
int sync_cond_wait(pthread_cond_t *c, SyncMutex *m);
int sync_cond_timedwait(pthread_cond_t *c, SyncMutex *m, const struct timespec *end);
#endif
