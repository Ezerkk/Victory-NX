/* SPDX-License-Identifier: GPL-2.0-or-later
 * Event queues (equeue) and what the other devices share. Rules, errors and the order of things follow
 * core/libraries/kernel/equeue.cpp of shadPS4. Only the events of the video card exist: the game does not import the
 * others. */
#include "devices.h"
#include "runtime.h"
#include <pthread.h>

#define ERROR(number) ((int32_t)(0x80020000u | (number)))
enum { BAD_HANDLE = 9, BAD_ADDRESS = 14, INVALID = 22, TOO_MANY = 24, TIMED_OUT = 60, NAME_TOO_LONG = 63 };
enum { QUEUES = 64, EVENTS = 32, NAME = 32, FIRST = 0x1000, CLEAR = 0x20 };
enum { QUEUE_USED = 1 };

typedef struct {
    int state;
    uint32_t turn; /* so that the handle of one that was deleted is not of the next one */
    int count;
    char name[NAME + 1];
    struct { Event event; bool triggered; } events[EVENTS];
} Queue;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t arrived = PTHREAD_COND_INITIALIZER; /* for all: there are few queues */
static Queue queues[QUEUES];

static pthread_mutex_t device_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_t device_threads[1 + 1 + 1 + 1 + 64]; /* the screen, the sound, who looks for what changed and the queues of the video card */
static int device_count;
volatile bool devices_stopping;

void device_thread(void *(*run)(void *), void *argument) {
    pthread_attr_t attributes;
    pthread_attr_init(&attributes);
    pthread_attr_setstacksize(&attributes, DEVICE_STACK);
    pthread_mutex_lock(&device_lock);
    if (device_count == sizeof device_threads / sizeof *device_threads ||
        pthread_create(&device_threads[device_count++], &attributes, run, argument)) boot_stop("uma thread do sistema não começou");
    pthread_mutex_unlock(&device_lock);
    pthread_attr_destroy(&attributes);
}
void devices_stop(void) {
    devices_stopping = true;
    gpu_wake();
    pthread_mutex_lock(&device_lock);
    while (device_count) pthread_join(device_threads[--device_count], NULL);
    pthread_mutex_unlock(&device_lock);
    devices_stopping = false;
}
struct timespec deadline_after(uint64_t microseconds) {
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    const uint64_t ns = (uint64_t)t.tv_nsec + microseconds % 1000000 * 1000;
    t.tv_sec += (time_t)(microseconds / 1000000 + ns / 1000000000);
    t.tv_nsec = (long)(ns % 1000000000);
    return t;
}

static Queue *find(int64_t handle) { /* with the lock */
    const uint64_t place = (uint64_t)handle - FIRST;
    Queue *q = &queues[place % QUEUES];
    return handle >= FIRST && q->state == QUEUE_USED && q->turn == place / QUEUES ? q : NULL;
}

bool events_add(int64_t queue, uint64_t id, int16_t filter, uint64_t user) {
    pthread_mutex_lock(&lock);
    Queue *q = find(queue);
    int i = 0;
    while (q && i < q->count && !(q->events[i].event.id == id && q->events[i].event.filter == filter)) ++i;
    if (q && i == EVENTS) boot_stop("eventos demais na fila '%s'", q->name);
    if (q && i == q->count) {
        q->events[q->count++].triggered = false;
        q->events[i].event = (Event){.id = id, .filter = filter, .flags = CLEAR};
    }
    if (q) q->events[i].event.user = user;
    pthread_mutex_unlock(&lock);
    return q;
}
bool events_remove(int64_t queue, uint64_t id, int16_t filter) {
    pthread_mutex_lock(&lock);
    Queue *q = find(queue);
    for (int i = 0; q && i < q->count; ++i) {
        if (q->events[i].event.id != id || q->events[i].event.filter != filter) continue;
        for (--q->count; i < q->count; ++i) q->events[i] = q->events[i + 1];
    }
    pthread_mutex_unlock(&lock);
    return q;
}
void events_trigger(uint64_t id, int16_t filter, uint64_t data) {
    pthread_mutex_lock(&lock);
    for (int n = 0; n < QUEUES; ++n) {
        Queue *q = &queues[n];
        for (int i = 0; q->state == QUEUE_USED && i < q->count; ++i) {
            Event *event = &q->events[i].event;
            if (event->id != id || event->filter != filter) continue;
            q->events[i].triggered = true;
            event->data = data;
        }
    }
    pthread_cond_broadcast(&arrived);
    pthread_mutex_unlock(&lock);
}

static ABI int32_t create(int64_t *out, const char *name) {
    if (!out || !name) return ERROR(INVALID);
    if (strlen(name) > NAME) return ERROR(NAME_TOO_LONG);
    int32_t result = ERROR(TOO_MANY);
    pthread_mutex_lock(&lock);
    for (int i = 0; result && i < QUEUES; ++i) {
        Queue *q = &queues[i];
        if (q->state) continue;
        *q = (Queue){.state = QUEUE_USED, .turn = q->turn + 1};
        strcpy(q->name, name);
        *out = FIRST + (int64_t)q->turn * QUEUES + i;
        result = 0;
    }
    pthread_mutex_unlock(&lock);
    return result;
}
static ABI int32_t destroy(int64_t handle) {
    pthread_mutex_lock(&lock);
    Queue *q = find(handle);
    if (q) q->state = 0;
    pthread_cond_broadcast(&arrived);
    pthread_mutex_unlock(&lock);
    return q ? 0 : ERROR(BAD_HANDLE);
}
static int take(Queue *q, Event *out, int most) {
    int count = 0;
    for (int i = 0; i < q->count && count < most; ++i) {
        if (!q->events[i].triggered) continue;
        out[count++] = q->events[i].event;
        q->events[i].triggered = false;
        q->events[i].event.data = 0;
    }
    return count;
}
static ABI int32_t wait_events(int64_t handle, Event *out, int32_t most, int32_t *count, const uint32_t *microseconds) {
    gpu_asked();
    pthread_mutex_lock(&lock);
    Queue *q = find(handle);
    int32_t result = !q ? ERROR(BAD_HANDLE) : !out ? ERROR(BAD_ADDRESS) : most < 1 ? ERROR(INVALID) : 0;
    int found = 0;
    if (!result) {
        const struct timespec end = deadline_after(microseconds ? *microseconds : 0);
        runtime_wait_begin("fila de eventos", (void *)(uintptr_t)handle, q->name, NULL, 0);
        while (!(found = take(q, out, most))) {
            if (!microseconds) pthread_cond_wait(&arrived, &lock);
            else if (!*microseconds || pthread_cond_timedwait(&arrived, &lock, &end)) { found = take(q, out, most); break; }
            if (find(handle) != q) break; /* deleted meanwhile */
        }
        runtime_wait_end();
        if (!found) result = find(handle) == q ? ERROR(TIMED_OUT) : ERROR(BAD_HANDLE);
    }
    pthread_mutex_unlock(&lock);
    if (count && (found || result == ERROR(INVALID) || result == ERROR(TIMED_OUT))) *count = found;
    return result;
}

const GuestExport guest_event_exports[] = {GUEST_EXPORT("sceKernelCreateEqueue", create), GUEST_EXPORT("sceKernelDeleteEqueue", destroy),
                                           GUEST_EXPORT("sceKernelWaitEqueue", wait_events), {NULL, NULL}};
