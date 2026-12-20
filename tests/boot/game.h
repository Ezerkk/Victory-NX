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
int scePadSetLightBar(int handle, const void *color); /* no one has this one, and the game does not use it */

typedef struct { uint64_t id; int16_t filter; uint16_t flags; uint32_t more; uint64_t data, user; } Event;
typedef struct {
    uint64_t count, time, ticks;
    int64_t argument;
    uint64_t submitted, zeros;
    int32_t from_gpu, pending, buffer;
    uint32_t zero;
} ScreenStatus;
int sceKernelCreateEqueue(Handle *out, const char *name);
int sceKernelDeleteEqueue(Handle queue);
int sceKernelWaitEqueue(Handle queue, Event *out, int most, int *count, uint32_t *microseconds);
int sceGnmAddEqEvent(Handle queue, uint64_t id, void *user);
int sceGnmDeleteEqEvent(Handle queue, uint64_t id);
int sceGnmGetEqEventType(const Event *event);
int sceGnmAreSubmitsAllowed(void);
uint32_t sceGnmDrawInitDefaultHardwareState200(uint32_t *commands, uint32_t size);
uint32_t sceGnmDispatchInitDefaultHardwareState(uint32_t *commands, uint32_t size);
int sceGnmSetVsShader(uint32_t *commands, uint32_t size, const uint32_t *shader, uint32_t modifier);
int sceGnmSetPsShader(uint32_t *commands, uint32_t size, const uint32_t *shader);
int sceGnmUpdatePsShader(uint32_t *commands, uint32_t size, const uint32_t *shader);
int sceGnmSetCsShader(uint32_t *commands, uint32_t size, const uint32_t *shader);
int sceGnmInsertPushMarker(uint32_t *commands, uint32_t size, const char *text);
int sceGnmInsertPopMarker(uint32_t *commands, uint32_t size);
int sceGnmInsertWaitFlipDone(uint32_t *commands, uint32_t size, int screen, uint32_t buffer);
int sceGnmSubmitCommandBuffers(uint32_t count, const uint32_t **draws, const uint32_t *sizes, const uint32_t **constants,
                               const uint32_t *constant_sizes);
int sceGnmSubmitAndFlipCommandBuffers(uint32_t count, const uint32_t **draws, const uint32_t *sizes, const uint32_t **constants,
                                      const uint32_t *constant_sizes, int screen, uint32_t buffer, uint32_t mode, int64_t argument);
int sceGnmSubmitDone(void);
int sceGnmMapComputeQueue(uint32_t pipe, uint32_t queue, const void *ring, uint32_t size, void *read_pointer);
int sceGnmUnmapComputeQueue(uint32_t number);
void sceGnmDingDong(uint32_t number, uint32_t next);
int sceVideoOutOpen(int user, int bus, int index, const void *parameters);
void sceVideoOutSetBufferAttribute(void *out, uint32_t format, int tiling, int aspect, uint32_t width, uint32_t height, uint32_t pitch);
int sceVideoOutRegisterBuffers(int handle, int start, void *const *buffers, int count, const void *attribute);
int sceVideoOutSetFlipRate(int handle, int rate);
int sceVideoOutGetFlipStatus(int handle, ScreenStatus *out);
int sceAudioOutInit(void);
int sceAudioOutOpen(int user, int type, int index, uint32_t frames, uint32_t rate, uint32_t format);
int sceAudioOutOutput(int port, const void *samples);
int sceAudioOutClose(int port);
int scePadInit(void);
int scePadOpen(int user, int type, int index, const void *parameters);
int scePadReadState(int handle, void *out);
int scePadSetVibration(int handle, const void *strength);
int scePadClose(int handle);
Handle sceAvPlayerInit(const void *setup);
int sceAvPlayerAddSource(Handle film, const char *path);
int sceAvPlayerStreamCount(Handle film);
int sceAvPlayerGetStreamInfo(Handle film, uint32_t stream, void *out);
int sceAvPlayerEnableStream(Handle film, uint32_t stream);
int sceAvPlayerStart(Handle film);
int sceAvPlayerStop(Handle film);
int sceAvPlayerIsActive(Handle film);
int sceAvPlayerGetVideoDataEx(Handle film, void *out);
int sceAvPlayerClose(Handle film);

/* devices.c */
int devices(void);
void bad_command(void);

/* module.c */
extern _Thread_local uint64_t module_thread;
extern int module_started;
#endif
