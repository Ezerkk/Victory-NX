/* SPDX-License-Identifier: GPL-2.0-or-later
 * What PS4 Core expects of Linux and the Switch's C library does not have, or has in another way (core_switch.c). It is
 * included before each file of the core, which stays as it is. */
#ifndef VICTORY_CORE_SWITCH_H
#define VICTORY_CORE_SWITCH_H
#define __TM_GMTOFF tm_gmtoff /* localtime_r below fills it */
#include <dirent.h>
#include <fcntl.h>
#include <ftw.h>
#include <setjmp.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#include "../sync.h"

#define pthread_mutex_t SyncMutex
#define pthread_mutexattr_t SyncMutexAttr
#undef PTHREAD_MUTEX_INITIALIZER
#undef PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP
#define CORE_MUTEX(type) {{PTHREAD_MUTEX_NORMAL, {.normal = __LOCK_INITIALIZER}}, type, 0, NULL}
#define PTHREAD_MUTEX_INITIALIZER CORE_MUTEX(PTHREAD_MUTEX_NORMAL)
#define PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP CORE_MUTEX(PTHREAD_MUTEX_RECURSIVE)
#define pthread_mutexattr_init sync_mutexattr_init
#define pthread_mutexattr_settype sync_mutexattr_settype
#define pthread_mutexattr_destroy sync_mutexattr_destroy
#define pthread_mutex_init sync_mutex_init
#define pthread_mutex_destroy sync_mutex_destroy
#define pthread_mutex_lock sync_mutex_lock
#define pthread_mutex_trylock sync_mutex_trylock
#define pthread_mutex_timedlock sync_mutex_timedlock
#define pthread_mutex_unlock sync_mutex_unlock
#define pthread_cond_wait sync_cond_wait
#define pthread_cond_timedwait sync_cond_timedwait

/* The system has two clocks, and none for the time of the processor: who asks for that gets the time that passed */
#undef CLOCK_REALTIME_COARSE
#undef CLOCK_MONOTONIC_COARSE
#undef CLOCK_THREAD_CPUTIME_ID
#undef CLOCK_PROCESS_CPUTIME_ID
#define CLOCK_REALTIME_COARSE CLOCK_REALTIME
#define CLOCK_MONOTONIC_COARSE CLOCK_MONOTONIC
#define CLOCK_THREAD_CPUTIME_ID CLOCK_MONOTONIC
#define CLOCK_PROCESS_CPUTIME_ID CLOCK_MONOTONIC
#ifndef RUSAGE_THREAD
#define RUSAGE_THREAD 1
#endif
int core_getrusage(int who, struct rusage *usage);
#define getrusage(who, usage) core_getrusage(who, usage)
struct tm *core_localtime(const time_t *time, struct tm *out);
#define localtime_r(time, out) core_localtime(time, out)

/* Files: a position of their own for pread and pwrite, and folders that open() accepts */
int core_open(const char *path, int flags, int mode);
ssize_t core_read(int file, void *buffer, size_t size);
ssize_t core_write(int file, const void *buffer, size_t size);
off_t core_lseek(int file, off_t offset, int whence);
ssize_t core_pread(int file, void *buffer, size_t size, off_t offset);
ssize_t core_pwrite(int file, const void *buffer, size_t size, off_t offset);
#define open(path, flags, mode) core_open(path, flags, mode)
#define read(file, buffer, size) core_read(file, buffer, size)
#define write(file, buffer, size) core_write(file, buffer, size)
#define lseek(file, offset, whence) core_lseek(file, offset, whence)
#define pread(file, buffer, size, offset) core_pread(file, buffer, size, offset)
#define pwrite(file, buffer, size, offset) core_pwrite(file, buffer, size, offset)
/* Only list_directory of runtime_file.c uses these, for what readdir does not say, and there `path` is the folder */
int core_stat_in(const char *folder, const char *name, struct stat *out);
#define fstatat(folder, name, out, flags) core_stat_in(path, name, out)
#define dirfd(folder) (-1)
int core_remove_tree(const char *path);
#define nftw(path, each, depth, flags) ((void)(each), core_remove_tree(path)) /* the core only erases folders with it */
FILE *core_fopen(const char *path, const char *mode); /* knows /dev/urandom */
#define fopen(path, mode) core_fopen(path, mode)
/* The C library declares these names with other arguments */
#define posix_close core_posix_close
#define posix_getdents core_posix_getdents
#endif
