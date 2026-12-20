/* SPDX-License-Identifier: GPL-2.0-or-later
 * The sound (libSceAudioOut), still silent: it takes the buffers of the program at the pace at which they would be
 * heard, which is what the program's sound threads live by. The ports, the formats and the errors follow
 * src/runtime_audio.c of PS4 Core, by HayatoG. */
#include "devices.h"
#include "runtime.h"
#include <pthread.h>

#define FAIL(number) ((int32_t)(0x80260000u | (number)))
enum { NOT_OPEN = 1, BAD_PORT = 3, FULL = 5, BAD_SIZE = 6, BAD_FORMAT = 7, BAD_RATE = 8, BAD_TYPE = 10, ALREADY = 14, NOT_READY = 15 };
enum { PORTS = 25, RATE = 48000, MARK = 0x20000000 };
typedef struct { bool open; int channels; uint32_t frames; uint64_t next, buffers; } Port;
static Port ports[PORTS];
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static bool ready;

static ABI int32_t audio_init(void) { return __atomic_exchange_n(&ready, true, __ATOMIC_ACQ_REL) ? FAIL(ALREADY) : 0; }
static ABI int32_t audio_open(int32_t user, int32_t type, int32_t index, uint32_t frames, uint32_t rate, uint32_t format) {
    (void)user; (void)index;
    static const struct { int type, first, count; } kinds[] = {{0, 0, 8}, {1, 8, 1}, {2, 9, 4}, {3, 13, 4}, {4, 17, 4}, {126, 21, 2}, {127, 23, 2}};
    static const uint8_t channels[8] = {1, 2, 8, 1, 2, 8, 8, 8}; /* from the 4th on, floats, but the 7th */
    if (!ready) return FAIL(NOT_READY);
    if (!frames || frames > 2048 || frames % 256) return FAIL(BAD_SIZE);
    if (rate != RATE) return FAIL(BAD_RATE);
    if ((format & 0xff) > 7) return FAIL(BAD_FORMAT);
    size_t kind = 0;
    while (kind < sizeof kinds / sizeof *kinds && kinds[kind].type != type) ++kind;
    if (kind == sizeof kinds / sizeof *kinds) return FAIL(BAD_TYPE);
    int32_t result = FAIL(FULL);
    pthread_mutex_lock(&lock);
    for (int i = kinds[kind].first; i < kinds[kind].first + kinds[kind].count; ++i) {
        if (ports[i].open) continue;
        ports[i] = (Port){.open = true, .channels = channels[format & 0xff], .frames = frames};
        result = type << 16 | i | MARK;
        break;
    }
    pthread_mutex_unlock(&lock);
    printf("som: porta do tipo %d, %u canais, %u amostras por vez, formato %#x: %#x\n", type, channels[format & 0xff], frames, format,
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
/* Comes back when the one before ends. Without data, it only waits for that. */
static ABI int32_t audio_output(int32_t handle, const void *data) {
    int32_t error;
    pthread_mutex_lock(&lock);
    Port *port = find(handle, &error);
    uint64_t until = 0;
    int32_t samples = 0;
    if (port) {
        const uint64_t now = now_ns(), length = (uint64_t)port->frames * 1000000000 / RATE;
        if (now > port->next + 8 * length) port->next = now; /* the first one, or it stopped for a while */
        until = port->next;
        if (data) {
            port->next += length;
            ++port->buffers;
            samples = (int32_t)port->frames * port->channels;
        }
    }
    pthread_mutex_unlock(&lock);
    if (!port) return error;
    runtime_wait_begin("o som", NULL, "porta", NULL, 0);
    sleep_until(until);
    runtime_wait_end();
    return samples;
}

void audio_report(void) {
    for (int i = 0; i < PORTS; ++i)
        if (ports[i].buffers) printf("som: porta %d, %llu envios (sem som ainda)\n", i, (unsigned long long)ports[i].buffers);
}

const GuestExport guest_audio_exports[] = {GUEST_EXPORT("sceAudioOutInit", audio_init), GUEST_EXPORT("sceAudioOutOpen", audio_open),
                                           GUEST_EXPORT("sceAudioOutOutput", audio_output), GUEST_EXPORT("sceAudioOutClose", audio_close),
                                           {NULL, NULL}};
