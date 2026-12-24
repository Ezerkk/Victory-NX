/* SPDX-License-Identifier: GPL-2.0-or-later
 * The films (libSceAvPlayer), as the program asks for them; film.c decodes them. One that cannot be read, or anywhere
 * without FFmpeg, is half a second of a black picture, so that the program goes through the same steps. The steps, the
 * notices and the structures follow core/libraries/avplayer of shadPS4. */
#include "devices.h"
#include "film.h"
#include "runtime.h"
#include <pthread.h>

enum { BAD_ARGUMENT = (int32_t)0x806a0001, FAILED = (int32_t)0x806a0002 };
enum { STOPPED = 1, READY = 2, PLAYING = 3 }; /* the notices that the program gets */
enum { WIDTH = 1920, HEIGHT = 1080, STORED_HEIGHT = 1088, PICTURE = WIDTH * STORED_HEIGHT * 3 / 2 };
enum { LENGTH = 500, FRAME = 33 }; /* milliseconds, of a black one */
enum { FEW = 2, MANY = 16 };       /* places for pictures, whatever the program asks for */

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
    uint64_t start, next_frame, pictures[MANY];
    unsigned turn;
    Film *film; /* NULL: a black one */
    FilmInfo info;
    X64Ctx *watcher;
} Player;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static unsigned films;

static void notify(const Player *p, uint32_t notice) {
    if (p->setup.events.notice) x64_call(guest_context(), p->setup.events.notice, 4, (const uint64_t[]){p->setup.events.object, notice, 0, 0});
}
static uint64_t passed(const Player *p) { return (now_ns() - p->start) / 1000000; }
static bool active(const Player *p) { return p->has_source && !p->stopped && (!p->playing || p->loop || passed(p) < p->info.length); }

/* The one that is heard: the last one that started. The program has no way to ask for the sound of a film, so it may play
 * it by itself, from another file: when it is not silent, the film is. */
static pthread_mutex_t heard_lock = PTHREAD_MUTEX_INITIALIZER;
static Player *heard;
static uint32_t loud_frames;
static bool quiet;
static void hear(Player *p) {
    pthread_mutex_lock(&heard_lock);
    heard = p;
    loud_frames = 0;
    quiet = false;
    pthread_mutex_unlock(&heard_lock);
}
static void no_longer_hear(const Player *p) {
    pthread_mutex_lock(&heard_lock);
    if (heard == p) heard = NULL;
    pthread_mutex_unlock(&heard_lock);
}
void movie_sound(float *sum, uint32_t frames) {
    pthread_mutex_lock(&heard_lock);
    if (heard && !heard->stopped && !quiet) {
        float loudest = 0;
        for (uint32_t i = 0; i < 2 * frames; ++i) loudest = sum[i] > loudest ? sum[i] : -sum[i] > loudest ? -sum[i] : loudest;
        if (loudest > 0.002f) loud_frames += frames;
        if (loud_frames >= 48000) { /* a whole second: not only a button */
            quiet = true;
            printf("filme: o jogo já toca um som durante ele; a faixa de som do filme fica calada\n");
        } else film_sound(heard->film, sum, frames);
    }
    pthread_mutex_unlock(&heard_lock);
}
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
    if (good && p->film) {
        film_start(p->film);
        if (film_has_sound(p->film)) hear(p);
    }
    if (good) notify(p, PLAYING);
    return good;
}

static void open_source(Player *p) {
    char here[1024];
    p->info = (FilmInfo){.width = WIDTH, .height = HEIGHT, .wide = WIDTH, .high = STORED_HEIGHT, .pitch = WIDTH, .size = PICTURE, .length = LENGTH};
#ifdef FILMS
    if (!runtime_file_translate(p->path, here, sizeof here)) p->film = film_open(here, &p->info);
#else
    (void)here;
#endif
    const FilmInfo *i = &p->info;
    if (!p->film) { printf("filme: %s: tela preta\n", p->path); return; }
    printf("filme: %s: %s, %ux%u, %.2f quadros por segundo, %.1f s; som: %s, %u canais, %u Hz\n", p->path, i->codec, i->width, i->height, i->rate,
           (double)i->length / 1000, *i->sound_codec ? i->sound_codec : "nenhum", i->sound_channels, i->sound_rate);
}
static void close_source(Player *p) {
    if (!p->film) return;
    no_longer_hear(p);
    FilmStats s;
    film_stats(p->film, &s);
    printf("filme: %s: %llu quadros decodificados, %llu mostrados, %llu atrasados, %s; ms por quadro: decodificar %.1f (o pior %.1f), copiar %.1f%s\n", p->path,
           (unsigned long long)s.decoded, (unsigned long long)s.shown, (unsigned long long)s.late, s.hard ? "pelo decodificador do console" : "pelo processador",
           s.decoded ? (double)s.decode_ns / 1e6 / (double)s.decoded : 0, (double)s.longest_ns / 1e6, s.shown ? (double)s.copy_ns / 1e6 / (double)s.shown : 0,
           s.failed ? "; PAROU no meio" : "");
    film_close(p->film);
    p->film = NULL;
}

/* The notices that do not come from what the program asks: the film is ready, and it ended */
static uint64_t watch(X64Ctx *ctx, void *argument) {
    Player *const p = argument;
    pthread_mutex_lock(&lock);
    p->watcher = ctx;
    while (!p->closing) {
        uint32_t notice = 0;
        const struct timespec soon = deadline_after(5000);
        if (p->has_source && !p->ready) {
            pthread_mutex_unlock(&lock); /* no one else looks at the film until it is ready */
            open_source(p);
            pthread_mutex_lock(&lock);
            if (p->film) film_loop(p->film, p->loop);
            p->ready = true;
            notice = READY;
        }
        else if (p->playing && !p->told_stop && !active(p)) { p->told_stop = true; notice = STOPPED; }
        else pthread_cond_timedwait(&changed, &lock, &soon);
        pthread_mutex_unlock(&lock);
        if (notice) notify(p, notice);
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
    *out = (Stream){.width = p->info.wide, .height = p->info.high, .aspect = (float)p->info.width / (float)p->info.height, .duration = p->info.length};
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
    if (good) no_longer_hear(p);
    if (good) notify(p, STOPPED);
    return good ? 0 : FAILED;
}
static ABI int32_t movie_active(const Player *p) { return p && active(p); }
static ABI int32_t movie_loop(Player *p, uint8_t loop) {
    if (!p) return BAD_ARGUMENT;
    if (!p->has_source) return FAILED;
    pthread_mutex_lock(&lock);
    p->loop = loop;
    if (p->ready && p->film) film_loop(p->film, loop);
    pthread_mutex_unlock(&lock);
    return 0;
}
static ABI int32_t movie_picture(Player *p, Picture *out) {
    if (!p || !out || !p->playing || !active(p) || (!p->film && passed(p) < p->next_frame)) return 0;
    const FilmInfo *i = &p->info;
    /* The video card may still be reading the last one: each picture goes to another place */
    const unsigned asked = (unsigned)(p->setup.pictures < FEW ? FEW : p->setup.pictures > MANY ? MANY : p->setup.pictures), places = p->film ? asked : 1;
    uint64_t *picture = &p->pictures[p->turn % places], at = p->next_frame;
    const bool made = !*picture;
    if (made) {
        *picture = x64_call(guest_context(), p->setup.memory.allocate_texture, 3, (const uint64_t[]){p->setup.memory.object, 256, i->size});
        if (!*picture) {
            if (!p->turn) return 0;
            p->turn = 0; /* no more of them: the ones there are go round */
            picture = &p->pictures[0];
        }
    }
    uint8_t *to = (uint8_t *)(uintptr_t)*picture;
    if (p->film) {
        if (!film_picture(p->film, passed(p), to, &at)) return 0;
        drawing_changed(*picture, i->size);
        ++p->turn;
    } else {
        if (made) {
            memset(to, 16, i->pitch * i->high); /* black, in the colors of a film */
            memset(to + i->pitch * i->high, 128, i->size - i->pitch * i->high);
        }
        p->next_frame += FRAME;
    }
    *out = (Picture){.data = *picture, .time = at, .width = i->wide, .height = i->high, .aspect = 1, .crop_right = i->pitch - i->width,
                     .crop_bottom = i->high - i->height, .pitch = i->pitch, .depth = 8, .color_depth = 8};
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
    close_source(p);
    for (int i = 0; i < MANY; ++i)
        if (p->pictures[i]) x64_call(guest_context(), p->setup.memory.release_texture, 2, (const uint64_t[]){p->setup.memory.object, p->pictures[i]});
    if (!inside) free(p);
    return 0;
}

void movie_report(void) { if (films) printf("filmes: %u\n", films); }

const GuestExport guest_movie_exports[] = {
    GUEST_EXPORT("sceAvPlayerInit", movie_init), GUEST_EXPORT("sceAvPlayerAddSource", movie_add), GUEST_EXPORT("sceAvPlayerStart", movie_start),
    GUEST_EXPORT("sceAvPlayerStop", movie_stop), GUEST_EXPORT("sceAvPlayerClose", movie_close), GUEST_EXPORT("sceAvPlayerIsActive", movie_active),
    GUEST_EXPORT("sceAvPlayerSetLooping", movie_loop), GUEST_EXPORT("sceAvPlayerStreamCount", movie_streams),
    GUEST_EXPORT("sceAvPlayerGetStreamInfo", movie_stream), GUEST_EXPORT("sceAvPlayerEnableStream", movie_enable),
    GUEST_EXPORT("sceAvPlayerGetVideoDataEx", movie_picture), {NULL, NULL}};
