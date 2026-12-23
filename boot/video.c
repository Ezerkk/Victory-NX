/* SPDX-License-Identifier: GPL-2.0-or-later
 * The screen (libSceVideoOut): buffers, the queue of frames that wait to be shown and the pace at which they are.
 * Rules and errors follow core/libraries/videoout of shadPS4, except for two things that make no one wait for nothing:
 * a frame that comes late is shown when it comes, not at the next refresh of a screen of 59.94 Hz (the real one is of who
 * draws, drawing.h, and has a pace of its own); and the buffer on the screen is free as soon as there is another frame to
 * take its place, since who draws made a copy of it. */
#include "devices.h"
#include <pthread.h>

#define FAIL(number) ((int32_t)(0x80290000u | (number)))
enum { BAD_VALUE = 1, BAD_PLACE = 2, BAD_PITCH = 4, BAD_TILING = 7, BAD_ASPECT = 8, BUSY = 9, BAD_HANDLE = 0xb, NO_SLOT = 0xf, OCCUPIED = 0x10 };
enum { HANDLE = 1, GROUPS = 4, PENDING = 16, REFRESH = 16683350 /* ns */ };

typedef struct {
    uint32_t format;
    int32_t tiling, aspect;
    uint32_t width, height, pitch, option, zero;
    uint64_t zeros;
} Attribute;
_Static_assert(sizeof(Attribute) == 40, "SceVideoOutBufferAttribute");
typedef struct {
    uint64_t count, time, ticks;
    int64_t argument;
    uint64_t submitted, zeros;
    int32_t from_gpu, pending, buffer;
    uint32_t zero;
} Status;
_Static_assert(sizeof(Status) == 64, "SceVideoOutFlipStatus");
uint64_t runtime_process_time_us(void), runtime_read_tsc(void); /* PS4 Core */

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t shown = PTHREAD_COND_INITIALIZER, queued = PTHREAD_COND_INITIALIZER;
static bool open, refreshing;
static int rate, group_count, kept = -1; /* kept: the buffer on the screen, until it is free */
static struct { const void *memory; bool used; } buffers[SCREEN_BUFFERS];
static _Alignas(64) uint64_t labels[SCREEN_BUFFERS];
static Attribute attribute;
static Status status = {.argument = -1, .buffer = -1};
static struct { uint32_t buffer; int64_t argument; } queue[PENDING];
static unsigned first;
static uint64_t started, first_flip, last_flip;

static void let_go(void) { /* with the lock: the one on the screen can be drawn again */
    if (kept >= 0) __atomic_store_n(&labels[kept], 0, __ATOMIC_RELEASE);
    kept = -1;
}
/* The oldest frame of the queue becomes the one on the screen, if the one before had its time there */
static void *refresh(void *unused) {
    (void)unused;
    host_thread(0, "tela");
    pthread_mutex_lock(&lock);
    started = now_ns();
    for (uint64_t due = 0; !devices_stopping;) {
        if (!status.pending) {
            const struct timespec soon = deadline_after(REFRESH / 1000);
            pthread_cond_timedwait(&queued, &lock, &soon);
            continue;
        }
        const uint64_t now = now_ns(), time = (uint64_t)(rate + 1) * REFRESH;
        if (now < due) {
            pthread_mutex_unlock(&lock);
            sleep_until(due);
            pthread_mutex_lock(&lock);
            continue;
        }
        due = now - due < REFRESH ? due + time : now + time; /* a small delay does not change the pace */
        const uint32_t buffer = queue[first].buffer;
        status.argument = queue[first].argument;
        status.buffer = (int32_t)buffer;
        status.time = runtime_process_time_us();
        status.ticks = runtime_read_tsc();
        ++status.count;
        --status.pending;
        --status.from_gpu;
        first = (first + 1) % PENDING;
        last_flip = now;
        if (!first_flip) first_flip = last_flip;
        if (status.count == 1) printf("primeiro quadro entregue à tela: %ux%u\n", attribute.width, attribute.height);
        let_go();
        kept = (int)buffer;
        if (status.pending) let_go();
        pthread_cond_broadcast(&shown);
    }
    refreshing = false;
    pthread_cond_broadcast(&shown);
    pthread_mutex_unlock(&lock);
    return NULL;
}

uint64_t *video_labels(int32_t handle) { return handle == HANDLE && open ? labels : NULL; }

void video_flip(uint32_t buffer, int64_t argument) {
    pthread_mutex_lock(&lock);
    while (status.pending == PENDING && !devices_stopping) pthread_cond_wait(&shown, &lock);
    if (status.pending == PENDING) { pthread_mutex_unlock(&lock); return; }
    const unsigned place = (first + (unsigned)status.pending) % PENDING;
    queue[place].buffer = buffer;
    queue[place].argument = argument;
    ++status.pending;
    ++status.from_gpu;
    if (status.pending == 1) let_go();
    pthread_cond_signal(&queued);
    status.submitted = runtime_read_tsc();
    pthread_mutex_unlock(&lock);
}

const void *video_buffer(uint32_t buffer, uint32_t *width, uint32_t *height, bool *bgra) {
    pthread_mutex_lock(&lock);
    const void *const memory = buffer < SCREEN_BUFFERS && buffers[buffer].used ? buffers[buffer].memory : NULL;
    *width = attribute.width;
    *height = attribute.height;
    *bgra = !(attribute.format & 0x2200); /* A8R8G8B8, and not A8B8G8R8 */
    pthread_mutex_unlock(&lock);
    return memory;
}

uint64_t video_frames(void) { return __atomic_load_n(&status.count, __ATOMIC_RELAXED); }
void video_report(void) {
    if (!open) return;
    const double seconds = (double)(last_flip - first_flip) / 1e9;
    static uint64_t time_before, frames_before;
    const uint64_t time = now_ns(), frames = status.count;
    const double passed = (double)(time - (time_before ? time_before : first_flip)) / 1e9;
    printf("tela: %llu quadros entregues em %llu atualizações (%.1f por segundo; %.1f desde o último aviso), %d na fila\n",
           (unsigned long long)frames, (unsigned long long)((time - started) / REFRESH), seconds > 0 ? (double)(frames - 1) / seconds : 0.0,
           passed > 0 ? (double)(frames - frames_before) / passed : 0.0, status.pending);
    time_before = time;
    frames_before = frames;
}

/* ---- What the program calls ---- */
static ABI int32_t video_open(int32_t user, int32_t bus, int32_t index, const void *parameters) {
    (void)user; (void)bus; (void)parameters;
    if (index) return FAIL(BAD_VALUE);
    pthread_mutex_lock(&lock);
    const bool already = open;
    open = true;
    if (!refreshing) device_thread(refresh, NULL);
    refreshing = true;
    pthread_mutex_unlock(&lock);
    return already ? FAIL(BUSY) : HANDLE;
}
static ABI void set_attribute(Attribute *out, uint32_t format, int32_t tiling, int32_t aspect, uint32_t width, uint32_t height,
                              uint32_t pitch) {
    *out = (Attribute){format, tiling, aspect, width, height, pitch, 0, 0, 0};
}
static int32_t check_buffers(int32_t handle, int32_t start, const void *const *memory, int32_t count, const Attribute *a) {
    if (!memory || !a) return BAD_PLACE;
    if (handle != HANDLE || !open) return BAD_HANDLE;
    if (group_count == GROUPS) return NO_SLOT;
    if (start < 0 || count < 0 || start > SCREEN_BUFFERS || count > SCREEN_BUFFERS - start) return BAD_VALUE;
    for (int i = start; i < start + count; ++i) if (buffers[i].used) return OCCUPIED;
    if (a->zero || a->zeros) return BAD_VALUE;
    if (a->aspect) return BAD_ASPECT;
    if (a->width > a->pitch) return BAD_PITCH;
    return a->tiling < 0 || a->tiling > 1 ? BAD_TILING : 0;
}
static ABI int32_t register_buffers(int32_t handle, int32_t start, const void *const *memory, int32_t count, const Attribute *a) {
    pthread_mutex_lock(&lock);
    int32_t result = check_buffers(handle, start, memory, count, a);
    if (result) result = FAIL(result);
    else {
        attribute = *a;
        for (int i = 0; i < count; ++i) {
            buffers[start + i].memory = memory[i];
            buffers[start + i].used = true;
            labels[start + i] = 0;
        }
        result = group_count++;
    }
    pthread_mutex_unlock(&lock);
    if (a) printf("tela: buffers %d a %d, %ux%u, linha de %u, formato %#x, organização %d: %#x\n", start, start + count - 1, a->width,
                  a->height, a->pitch, a->format, a->tiling, (unsigned)result);
    return result;
}
static ABI int32_t set_rate(int32_t handle, int32_t value) {
    if (handle != HANDLE || !open) return FAIL(BAD_HANDLE);
    if (value < 0 || value > 2) return FAIL(BAD_VALUE);
    pthread_mutex_lock(&lock);
    if (rate != value) printf("tela: %d atualizações para cada quadro\n", value + 1);
    rate = value;
    pthread_mutex_unlock(&lock);
    return 0;
}
static ABI int32_t get_status(int32_t handle, Status *out) {
    if (!out) return FAIL(BAD_PLACE);
    if (handle != HANDLE || !open) return FAIL(BAD_HANDLE);
    pthread_mutex_lock(&lock);
    *out = status;
    pthread_mutex_unlock(&lock);
    return 0;
}

const GuestExport guest_video_exports[] = {
    GUEST_EXPORT("sceVideoOutOpen", video_open), GUEST_EXPORT("sceVideoOutSetBufferAttribute", set_attribute),
    GUEST_EXPORT("sceVideoOutRegisterBuffers", register_buffers), GUEST_EXPORT("sceVideoOutSetFlipRate", set_rate),
    GUEST_EXPORT("sceVideoOutGetFlipStatus", get_status), {NULL, NULL}};
