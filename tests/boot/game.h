/* SPDX-License-Identifier: GPL-2.0-or-later
 * A program written for test_boot.c, which uses the system as a game does, and the functions of the PS4 that it calls */
#ifndef BOOT_GAME_H
#define BOOT_GAME_H
#include <stdint.h>
#define PUBLIC __attribute__((visibility("default")))
typedef struct { int64_t seconds, nanoseconds; } Time;
typedef void *Handle;

int *__error(void);
void __stack_chk_fail(void);
extern uint64_t __stack_chk_guard;
extern const char *__progname;
_Noreturn void _exit(int status);
void *mmap(void *address, uint64_t size, int protection, int flags, int file, int64_t offset);
int munmap(void *address, uint64_t size);
int msync(void *address, uint64_t size, int flags);
int clock_gettime(int clock, Time *out);
int gettimeofday(int64_t *out, void *zone);
int getrusage(int who, int64_t *out);
int sysctl(const int *name, uint32_t count, void *old, uint64_t *old_size, const void *new, uint64_t new_size);
int sceKernelGettimezone(int32_t *out);
uint64_t sceKernelGetProcessTime(void);
uint64_t sceKernelReadTsc(void);
uint64_t sceKernelGetTscFrequency(void);
void *sceKernelGetProcParam(void);
int sceKernelUsleep(uint32_t microseconds);
uint64_t sceKernelGetDirectMemorySize(void);
int sceKernelAllocateDirectMemory(int64_t low, int64_t high, uint64_t size, uint64_t alignment, int type, int64_t *out);
int sceKernelMapDirectMemory(void **address, uint64_t size, int protection, int flags, int64_t physical, uint64_t alignment);
int sceKernelReleaseDirectMemory(int64_t start, uint64_t size);
int sceKernelMapFlexibleMemory(void **address, uint64_t size, int protection, int flags);
int sceKernelMunmap(void *address, uint64_t size);
int sceKernelOpen(const char *path, int flags, int mode);
int sceKernelClose(int file);
int64_t sceKernelRead(int file, void *buffer, uint64_t size);
int64_t sceKernelWrite(int file, const void *buffer, uint64_t size);
int64_t sceKernelPread(int file, void *buffer, uint64_t size, int64_t offset);
int64_t sceKernelPwrite(int file, const void *buffer, uint64_t size, int64_t offset);
int64_t sceKernelLseek(int file, int64_t offset, int whence);
int sceKernelFstat(int file, void *out);
int sceKernelStat(const char *path, void *out);
int sceKernelGetdirentries(int file, char *buffer, uint64_t size, int64_t *base);
int sceKernelFtruncate(int file, int64_t size);
int sceKernelRename(const char *from, const char *to);
int sceKernelUnlink(const char *path);
int sceKernelMkdir(const char *path, int mode);
int sceKernelRmdir(const char *path);
int sceKernelCreateEventFlag(Handle *out, const char *name, uint32_t kind, uint64_t first, const void *options);
int sceKernelSetEventFlag(Handle flag, uint64_t bits);
int sceKernelWaitEventFlag(Handle flag, uint64_t bits, uint32_t mode, uint64_t *out, uint32_t *microseconds);
int sceKernelDeleteEventFlag(Handle flag);
int scePthreadAttrInit(Handle *attributes);
int scePthreadAttrDestroy(Handle *attributes);
int scePthreadAttrGet(Handle thread, Handle *attributes);
int scePthreadAttrSetstacksize(Handle *attributes, uint64_t size);
int scePthreadAttrSetdetachstate(Handle *attributes, int detached);
int scePthreadAttrSetschedparam(Handle *attributes, const int *priority);
int scePthreadAttrSetaffinity(Handle *attributes, uint64_t mask);
int scePthreadAttrGetaffinity(Handle *attributes, uint64_t *mask);
int scePthreadCreate(Handle *out, Handle *attributes, void *(*run)(void *), void *argument, const char *name);
int scePthreadJoin(Handle thread, void **result);
int scePthreadDetach(Handle thread);
_Noreturn void scePthreadExit(void *result);
Handle scePthreadSelf(void);
int scePthreadEqual(Handle a, Handle b);
int scePthreadSetprio(Handle thread, int priority);
int scePthreadGetprio(Handle thread, int *priority);
int scePthreadOnce(int *state, void (*run)(void));
int scePthreadKeyCreate(uint32_t *key, void (*destructor)(void *));
int scePthreadKeyDelete(uint32_t key);
int scePthreadSetspecific(uint32_t key, const void *value);
void *scePthreadGetspecific(uint32_t key);
int scePthreadMutexattrInit(Handle *attributes);
int scePthreadMutexattrSettype(Handle *attributes, int type);
int scePthreadMutexInit(Handle *mutex, Handle *attributes, const char *name);
int scePthreadMutexLock(Handle *mutex);
int scePthreadMutexTrylock(Handle *mutex);
int scePthreadMutexUnlock(Handle *mutex);
int scePthreadMutexDestroy(Handle *mutex);
int scePthreadCondInit(Handle *condition, Handle *attributes, const char *name);
int scePthreadCondWait(Handle *condition, Handle *mutex);
int scePthreadCondTimedwait(Handle *condition, Handle *mutex, uint32_t microseconds);
int scePthreadCondSignal(Handle *condition);
int scePthreadCondBroadcast(Handle *condition);
int scePthreadCondDestroy(Handle *condition);
int scePthreadRwlockInit(Handle *lock, Handle *attributes, const char *name);
int scePthreadRwlockRdlock(Handle *lock);
int scePthreadRwlockTrywrlock(Handle *lock);
int scePthreadRwlockUnlock(Handle *lock);
int scePthreadRwlockWrlock(Handle *lock);
int sceKernelCreateEqueue(Handle *out, const char *name); /* no one has this one yet */

/* module.c */
extern _Thread_local uint64_t module_thread;
extern int module_started;
#endif
