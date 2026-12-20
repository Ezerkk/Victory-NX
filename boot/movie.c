/* SPDX-License-Identifier: GPL-2.0-or-later
 * The films (libSceAvPlayer). They are not decoded yet: each one is half a second of a black picture, so that the
 * program goes through the same steps. The steps, the notices and the structures follow core/libraries/avplayer of
 * shadPS4. */
#include "devices.h"
#include <pthread.h>

enum { BAD_ARGUMENT = (int32_t)0x806a0001, FAILED = (int32_t)0x806a0002 };
enum { STOPPED = 1, READY = 2, PLAYING = 3 }; /* the notices that the program gets */
enum { WIDTH = 1920, HEIGHT = 1080, STORED_HEIGHT = 1088, PICTURE = WIDTH * STORED_HEIGHT * 3 / 2 };
enum { LENGTH = 500, FRAME = 33 }; /* milliseconds */

typedef struct {
    struct { uint64_t object, allocate, release, allocate_texture, release_texture; } memory;
    struct { uint64_t object, open, close, read, size; } file;
    struct { uint64_t object, notice; } events;
    uint32_t debug, priority;
    int32_t pictures;
    uint8_t start_alone, zeros[3];
    const char *language;
} Setup;
_Static_assert(sizeof(Setup) == 120, "SceAvPlayerInitData");
typedef struct {
    uint32_t type, zero, width, height;
    float aspect;
    char language[4];
    uint64_t duration, start;
} Stream;
_Static_assert(sizeof(Stream) == 40, "SceAvPlayerStreamInfo");
typedef struct {
    uint64_t data;
    uint32_t zero;
    uint64_t time;
    uint32_t width, height;
    float aspect;
    char language[4];
    uint32_t rate, crop_left, crop_right, crop_top, crop_bottom, pitch;
    uint8_t depth, color_depth, full_range, zeros[37];
} Picture;
_Static_assert(sizeof(Picture) == 104 && offsetof(Picture, width) == 24, "SceAvPlayerFrameInfoEx");

typedef struct {
    Setup setup;
    char path[256];
    bool has_source, ready, playing, stopped, told_stop, loop, closing, gone;
    uint64_t start, next_frame, picture;
    X64Ctx *watcher;
} Player;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static unsigned films;

static void tell(const Player *p, uint32_t notice) {
    if (p->setup.events.notice) x64_call(guest_context(), p->setup.events.notice, 4, (const uint64_t[]){p->setup.events.object, notice, 0, 0});
}
static uint64_t passed(const Player *p) { return (now_ns() - p->start) / 1000000; }
static bool active(const Player *p) { return p->has_source && !p->stopped && (!p->playing || p->loop || passed(p) < LENGTH); }
static bool begin(Player *p) {
    pthread_mutex_lock(&lock);
    const bool good = p->ready;
    if (good) {
        p->start = now_ns();
        p->next_frame = 0;
        p->playing = true;
        p->stopped = p->told_stop = false;
    }
    pthread_mutex_unlock(&lock);
    if (good) tell(p, PLAYING);
    return good;
}

/* The notices that do not come from what the program asks: the film is ready, and it ended */
static uint64_t watch(X64Ctx *ctx, void *argument) {
    Player *const p = argument;
    pthread_mutex_lock(&lock);
    p->watcher = ctx;
    while (!p->closing) {
        uint32_t notice = 0;
        const struct timespec soon = deadline_after(5000);
        if (p->has_source && !p->ready) { p->ready = true; notice = READY; }
        else if (p->playing && !p->told_stop && !active(p)) { p->told_stop = true; notice = STOPPED; }
        else pthread_cond_timedwait(&changed, &lock, &soon);
        pthread_mutex_unlock(&lock);
        if (notice) tell(p, notice);
        if (notice == READY && (p->setup.start_alone || !p->setup.events.notice)) begin(p);
        pthread_mutex_lock(&lock);
    }
    p->gone = true;
    pthread_cond_broadcast(&changed);
    pthread_mutex_unlock(&lock);
    return 0;
}

static ABI Player *movie_init(const Setup *setup) {
    if (!setup || !setup->memory.allocate || !setup->memory.release || !setup->memory.allocate_texture || !setup->memory.release_texture)
        return NULL;
    Player *p = calloc(1, sizeof *p);
    if (!p) return NULL;
    p->setup = *setup;
    if (guest_thread_start("filme", watch, p)) return p;
    free(p);
    return NULL;
}
static ABI int32_t movie_add(Player *p, const char *path) {
    if (!p) return BAD_ARGUMENT;
    if (!path || !*path || p->has_source) return FAILED;
    printf("filme: %s (ainda sem imagem: tela preta)\n", path);
    pthread_mutex_lock(&lock);
    snprintf(p->path, sizeof p->path, "%s", path);
    p->has_source = true;
    ++films;
    pthread_cond_broadcast(&changed);
    pthread_mutex_unlock(&lock);
    return 0;
}
static ABI int32_t movie_streams(const Player *p) { return !p ? BAD_ARGUMENT : p->ready ? 1 : FAILED; }
static ABI int32_t movie_stream(const Player *p, uint32_t number, Stream *out) {
    if (!p || !out) return BAD_ARGUMENT;
    if (!p->ready || number) return FAILED;
    *out = (Stream){.width = WIDTH, .height = HEIGHT, .aspect = 1, .duration = LENGTH};
    return 0;
}
static ABI int32_t movie_enable(const Player *p, uint32_t number) { return !p ? BAD_ARGUMENT : p->ready && !number ? 0 : FAILED; }
static ABI int32_t movie_start(Player *p) { return !p ? BAD_ARGUMENT : begin(p) ? 0 : FAILED; }
static ABI int32_t movie_stop(Player *p) {
    if (!p) return BAD_ARGUMENT;
    pthread_mutex_lock(&lock);
    const bool good = p->has_source && !p->stopped;
    if (good) p->stopped = p->told_stop = true;
    pthread_mutex_unlock(&lock);
    if (good) tell(p, STOPPED);
    return good ? 0 : FAILED;
}
static ABI int32_t movie_active(const Player *p) { return p && active(p); }
static ABI int32_t movie_loop(Player *p, uint8_t loop) {
    if (!p) return BAD_ARGUMENT;
    if (!p->has_source) return FAILED;
    p->loop = loop;
    return 0;
}
static ABI int32_t movie_picture(Player *p, Picture *out) {
    if (!p || !out || !p->playing || !active(p) || passed(p) < p->next_frame) return 0;
    if (!p->picture) {
        p->picture = x64_call(guest_context(), p->setup.memory.allocate_texture, 3, (const uint64_t[]){p->setup.memory.object, 256, PICTURE});
        if (!p->picture) return 0;
        memset((void *)(uintptr_t)p->picture, 16, WIDTH * STORED_HEIGHT); /* black, in the colors of a film */
        memset((void *)(uintptr_t)(p->picture + WIDTH * STORED_HEIGHT), 128, PICTURE - WIDTH * STORED_HEIGHT);
    }
    *out = (Picture){.data = p->picture, .time = p->next_frame, .width = WIDTH, .height = STORED_HEIGHT, .aspect = 1,
                     .crop_bottom = STORED_HEIGHT - HEIGHT, .pitch = WIDTH, .depth = 8, .color_depth = 8};
    p->next_frame += FRAME;
    return 1;
}
static ABI int32_t movie_close(Player *p) {
    if (!p) return BAD_ARGUMENT;
    pthread_mutex_lock(&lock);
    p->closing = true;
    pthread_cond_broadcast(&changed);
    const bool inside = p->watcher == guest_context(); /* closed by its own notice */
    while (!inside && !p->gone) pthread_cond_wait(&changed, &lock);
    pthread_mutex_unlock(&lock);
    if (p->picture) x64_call(guest_context(), p->setup.memory.release_texture, 2, (const uint64_t[]){p->setup.memory.object, p->picture});
    if (!inside) free(p);
    return 0;
}

void movie_report(void) { if (films) printf("filmes: %u (tela preta)\n", films); }

const GuestExport guest_movie_exports[] = {
    GUEST_EXPORT("sceAvPlayerInit", movie_init), GUEST_EXPORT("sceAvPlayerAddSource", movie_add), GUEST_EXPORT("sceAvPlayerStart", movie_start),
    GUEST_EXPORT("sceAvPlayerStop", movie_stop), GUEST_EXPORT("sceAvPlayerClose", movie_close), GUEST_EXPORT("sceAvPlayerIsActive", movie_active),
    GUEST_EXPORT("sceAvPlayerSetLooping", movie_loop), GUEST_EXPORT("sceAvPlayerStreamCount", movie_streams),
    GUEST_EXPORT("sceAvPlayerGetStreamInfo", movie_stream), GUEST_EXPORT("sceAvPlayerEnableStream", movie_enable),
    GUEST_EXPORT("sceAvPlayerGetVideoDataEx", movie_picture), {NULL, NULL}};
