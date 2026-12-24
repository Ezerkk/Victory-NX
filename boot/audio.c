/* SPDX-License-Identifier: GPL-2.0-or-later
 * The sound (libSceAudioOut). Each port of the program has a queue; a thread of this folder adds them all (mix.c) and gives
 * them to who plays (host_sound_play), which sets the pace. Where nobody plays, the clock does. The ports, the formats and
 * the errors follow src/runtime_audio.c of PS4 Core, by HayatoG. */
#include "devices.h"
#include "mix.h"
#include "runtime.h"
#include <pthread.h>

#define FAIL(number) ((int32_t)(0x80260000u | (number)))
enum { NOT_OPEN = 1, BAD_PORT = 3, FULL = 5, BAD_SIZE = 6, BAD_FORMAT = 7, BAD_RATE = 8, BAD_TYPE = 10, ALREADY = 14, NOT_READY = 15 };
enum { PORTS = 25, RATE = 48000, MARK = 0x20000000 };
enum { BLOCK = 256, MOST_FRAMES = 2048, AHEAD = 2048, ROOM = AHEAD + MOST_FRAMES }; /* AHEAD: 43 ms, for when the program is late */
typedef struct {
    bool open, dry; /* dry: it had something, and that ended */
    uint32_t frames, format, first, count, idle; /* the queue, in frames; for how many blocks it has been empty */
    uint64_t buffers, gaps;
    float loudest, recent, queue[ROOM][2];
} Port;
static Port ports[PORTS];
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t taken = PTHREAD_COND_INITIALIZER;
static bool ready, playing, heard; /* heard: there is who plays */
static float lowest = 1; /* what the limiter came down to since the last report: that much of every sound */

/* The next block of all the ports together. With the lock. */
static void take(float *sum) {
    memset(sum, 0, 2 * BLOCK * sizeof *sum);
    for (Port *port = ports; port < ports + PORTS; ++port) {
        if (!port->open) continue;
        const uint32_t count = port->count < BLOCK ? port->count : BLOCK;
        for (uint32_t i = 0; i < count; ++i) {
            const float *frame = port->queue[(port->first + i) % ROOM];
            sum[2 * i] += frame[0];
            sum[2 * i + 1] += frame[1];
        }
        port->first = (port->first + count) % ROOM;
        port->count -= count;
        port->idle = count ? 0 : port->idle + 1;
        if (count < BLOCK && !port->dry) { port->dry = true; ++port->gaps; }
    }
}
static void *play(void *unused) {
    (void)unused;
    host_thread(0, "som");
    const bool sound = host_sound_start();
    __atomic_store_n(&heard, sound, __ATOMIC_RELAXED);
    if (!sound) printf("som: aqui ninguém toca, só o tempo é contado\n");
    float limiter = 1;
    for (uint64_t next = now_ns(); !devices_stopping;) {
        float sum[2 * BLOCK];
        int16_t block[2 * BLOCK];
        pthread_mutex_lock(&lock);
        take(sum);
        pthread_cond_broadcast(&taken);
        pthread_mutex_unlock(&lock);
        movie_sound(sum, BLOCK);
        if (sound) {
            mix_finish(block, sum, BLOCK, &limiter);
            if (limiter < lowest) lowest = limiter;
            host_sound_play(block, BLOCK);
        } else {
            next += (uint64_t)BLOCK * 1000000000 / RATE;
            if (now_ns() > next + 100000000) next = now_ns();
            sleep_until(next);
        }
    }
    host_sound_stop();
    pthread_mutex_lock(&lock);
    playing = false;
    pthread_cond_broadcast(&taken);
    pthread_mutex_unlock(&lock);
    return NULL;
}

static ABI int32_t audio_init(void) { return __atomic_exchange_n(&ready, true, __ATOMIC_ACQ_REL) ? FAIL(ALREADY) : 0; }
static ABI int32_t audio_open(int32_t user, int32_t type, int32_t index, uint32_t frames, uint32_t rate, uint32_t format) {
    (void)user; (void)index;
    static const struct { int type, first, count; } kinds[] = {{0, 0, 8}, {1, 8, 1}, {2, 9, 4}, {3, 13, 4}, {4, 17, 4}, {126, 21, 2}, {127, 23, 2}};
    if (!ready) return FAIL(NOT_READY);
    if (!frames || frames > MOST_FRAMES || frames % 256) return FAIL(BAD_SIZE);
    if (rate != RATE) return FAIL(BAD_RATE);
    if ((format & 0xff) >= MIX_FORMATS) return FAIL(BAD_FORMAT);
    size_t kind = 0;
    while (kind < sizeof kinds / sizeof *kinds && kinds[kind].type != type) ++kind;
    if (kind == sizeof kinds / sizeof *kinds) return FAIL(BAD_TYPE);
    int32_t result = FAIL(FULL);
    pthread_mutex_lock(&lock);
    for (int i = kinds[kind].first; i < kinds[kind].first + kinds[kind].count; ++i) {
        if (ports[i].open) continue;
        Port *port = &ports[i];
        memset(port, 0, sizeof *port);
        port->open = port->dry = true;
        port->idle = AHEAD;
        port->frames = frames;
        port->format = format & 0xff;
        if (!playing) device_thread(play, NULL);
        playing = true;
        result = type << 16 | i | MARK;
        break;
    }
    pthread_mutex_unlock(&lock);
    printf("som: porta do tipo %d, %d canais, %u amostras por vez, formato %#x: %#x\n", type, mix_channels(format & 0xff), frames, format,
           (unsigned)result);
    return result;
}
static Port *find(int32_t handle, int32_t *error) {
    const int number = handle & 0xff;
    const bool good = (handle & 0x3f000000) == MARK && number < PORTS;
    *error = !good ? FAIL(BAD_PORT) : !ports[number].open ? FAIL(NOT_OPEN) : 0;
    return *error ? NULL : &ports[number];
}
static ABI int32_t audio_close(int32_t handle) {
    int32_t error;
    pthread_mutex_lock(&lock);
    Port *port = find(handle, &error);
    if (port) port->open = false;
    pthread_mutex_unlock(&lock);
    return error;
}
/* Comes back when the one before ends, but for the ones that are kept ahead. Without data, it only waits for that. */
static ABI int32_t audio_output(int32_t handle, const void *data) {
    int32_t error;
    runtime_wait_begin("o som", NULL, "porta", NULL, 0);
    pthread_mutex_lock(&lock);
    Port *port = find(handle, &error);
    while (port && port->count > AHEAD && playing) {
        pthread_cond_wait(&taken, &lock);
        port = find(handle, &error);
    }
    if (port && data && port->count <= AHEAD) {
        if (port->idle > AHEAD / BLOCK) { /* the first one, or it stopped for a while: some silence, to have what is kept ahead */
            memset(port->queue, 0, sizeof port->queue);
            port->first = 0;
            port->count = AHEAD;
        }
        float stereo[2 * BLOCK];
        const uint32_t size = mix_channels(port->format) * (port->format >= 3 && port->format != 6 ? sizeof(float) : sizeof(int16_t));
        for (uint32_t done = 0; done < port->frames; done += BLOCK) {
            const float loudest = mix_down(stereo, (const uint8_t *)data + (size_t)done * size, port->format, BLOCK);
            if (loudest > port->loudest) port->loudest = loudest;
            if (loudest > port->recent) port->recent = loudest;
            for (uint32_t i = 0; i < BLOCK; ++i) memcpy(port->queue[(port->first + port->count + i) % ROOM], &stereo[2 * i], sizeof *port->queue);
            port->count += BLOCK;
        }
        port->idle = 0;
        port->dry = false;
        ++port->buffers;
    }
    const int32_t samples = !port ? error : data ? (int32_t)port->frames * mix_channels(port->format) : 0;
    pthread_mutex_unlock(&lock);
    runtime_wait_end();
    return samples;
}

void audio_report(void) {
    for (int i = 0; i < PORTS; ++i) {
        if (!ports[i].buffers) continue;
        printf("som: porta %d, %llu envios%s, o mais alto %.3f (agora %.3f), faltou som %llu vezes\n", i, (unsigned long long)ports[i].buffers,
               heard ? "" : " (ninguém toca)", (double)ports[i].loudest, (double)ports[i].recent, (unsigned long long)ports[i].gaps);
        ports[i].recent = 0;
    }
    if (heard) printf("som: o limitador deixou no mínimo %.0f%% do volume\n", 100 * (double)lowest);
    lowest = 1;
}

const GuestExport guest_audio_exports[] = {GUEST_EXPORT("sceAudioOutInit", audio_init), GUEST_EXPORT("sceAudioOutOpen", audio_open),
                                           GUEST_EXPORT("sceAudioOutOutput", audio_output), GUEST_EXPORT("sceAudioOutClose", audio_close),
                                           {NULL, NULL}};
