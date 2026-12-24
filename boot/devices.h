/* SPDX-License-Identifier: GPL-2.0-or-later
 * What the parts that stand for the PS4's devices ask of each other: event queues (events.c), the screen (video.c), the
 * video card (gpu.c, and gnm.c, where the program talks to it), the gamepad (pad.c), the sound (audio.c) and the films
 * (movie.c). All of it takes the time it takes on the PS4, also where nothing is drawn or heard. */
#ifndef VICTORY_DEVICES_H
#define VICTORY_DEVICES_H
#include "boot.h"
#include "drawing.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#ifdef _WIN32
void compat_sleep_ns(uint64_t ns); /* of PS4 Core: finer than the system's own */
#endif

#define ABI __attribute__((sysv_abi))
extern const GuestExport guest_event_exports[], guest_video_exports[], guest_gnm_exports[], guest_pad_exports[],
    guest_audio_exports[], guest_movie_exports[];

static inline uint64_t now_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000 + (uint64_t)t.tv_nsec;
}
static inline void sleep_ns(uint64_t time) {
#ifdef _WIN32
    compat_sleep_ns(time);
#else
    nanosleep(&(struct timespec){(time_t)(time / 1000000000), (long)(time % 1000000000)}, NULL);
#endif
}
static inline void sleep_until(uint64_t end) {
    for (uint64_t now = now_ns(); now < end; now = now_ns()) sleep_ns(end - now);
}
/* A thread of this system, not of the program, that goes on until devices_stopping */
void device_thread(void *(*run)(void *), void *argument);
extern volatile bool devices_stopping;
void devices_stop(void); /* when the program ended: waits for all of them */
void gpu_wake(void);     /* for devices_stop */
/* For a pthread_cond_timedwait that must end after so many microseconds */
struct timespec deadline_after(uint64_t microseconds);

/* ---- Event queues ---- */
enum { EVENT_GRAPHICS = -14 };
typedef struct {
    uint64_t id;
    int16_t filter;
    uint16_t flags;
    uint32_t filter_flags;
    uint64_t data, user;
} Event;
_Static_assert(sizeof(Event) == 32, "SceKernelEvent");
bool events_add(int64_t queue, uint64_t id, int16_t filter, uint64_t user); /* false: there is no such queue */
bool events_remove(int64_t queue, uint64_t id, int16_t filter);
void events_trigger(uint64_t id, int16_t filter, uint64_t data); /* in all the queues that asked for it */

/* ---- The screen ---- */
enum { SCREEN_BUFFERS = 16 };
uint64_t *video_labels(int32_t handle); /* one for each buffer, 1 while it waits or is on the screen; or NULL */
void video_flip(uint32_t buffer, int64_t argument); /* the video card got to the end of the frame */
const void *video_buffer(uint32_t buffer, uint32_t *width, uint32_t *height, bool *bgra); /* its memory */
uint64_t video_frames(void); /* how many were shown */
void video_report(void);

/* ---- The video card ---- */
enum { GPU_EVENT_END = 0x40, COMPUTE_PIPES = 7, COMPUTE_QUEUES = 8 };
enum { NOP_FLIP = 0x68750776 }; /* the mark that gnm.c leaves where the frame ends */
void gpu_submit(const uint32_t *commands, uint32_t size, const uint32_t *constants, uint32_t constants_size); /* in dwords */
void gpu_queue_flip(uint32_t buffer, int64_t argument, const uint32_t *commands); /* for the next NOP_FLIP, in order */
void gpu_asked(void); /* the program is going to wait for an event */
void gpu_frame_done(void);
bool gpu_accepts(void); /* false: the last frame is still running, and the next gpu_submit will wait for it */
uint32_t gpu_map_ring(uint32_t pipe, const uint32_t *ring, uint32_t size, uint32_t *read_pointer); /* its number, 0: no more */
void gpu_unmap_ring(uint32_t number);
void gpu_ring_bell(uint32_t number, uint32_t next);
const char *gpu_here(void); /* what the thread that calls is doing for the video card, or NULL */
void gpu_report(void);

/* ---- Telling the program that a frame ended when it starts (ahead.c) ---- */
bool ahead_next(const void *commands); /* a frame starts, with these commands. True: the program can be told already */
void ahead_report(void);

/* ---- What the program asks of the video card, counted (census.c) ---- */
typedef struct { bool indexed, indirect; uint32_t index_type, instances; } DrawKind;
/* The registers of the shaders, of the context and of the user, each kind from its own 0 */
void census_draw(const uint32_t *shader, const uint32_t *context, const uint32_t *uconfig, const DrawKind *draw);
void census_dispatch(const uint32_t *shader);
void census_frame(void);
void census_start(const char *folder); /* the shaders are saved there */
void census_report(void);              /* once */
bool host_try(void (*work)(void *), void *argument); /* in a thread of its own. False: it crashed. Only on the PC */

void pad_report(void);
void audio_report(void);
void movie_report(void);
void movie_sound(float *sum, uint32_t frames); /* adds the sound of the film, two channels at 48 kHz, if no one else plays */
#endif
