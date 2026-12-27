/* SPDX-License-Identifier: GPL-2.0-or-later
 * The program's threads: each one is a thread of this system with its own registers (X64Ctx), variables and stack. The
 * rules of each function, its errors and the marks of who waits for what follow runtime_thread.c and runtime_kernel.c
 * of PS4 Core, by HayatoG, which run the original x86 code instead. */
#include "../src/victory_imports.h"
#include "devices.h"
#include "pace.h"
#include "runtime.h"
#include <pthread.h>
#include <sched.h>
#include <setjmp.h>
#include <string.h>
#include <time.h>

#define ERROR(number) ((int32_t)(0x80020000u | (number)))
enum { NOT_FOUND = 3, DEADLOCK = 11, NO_MEMORY = 12, INVALID = 22, AGAIN = 35 }; /* FreeBSD's numbers */
enum { KEYS = 256, WAITS = 8, DESTRUCTOR_ROUNDS = 4, ATTRIBUTES = 0x41545452 };
enum { GUEST_STACK = 1 << 20, GUEST_STACK_LEAST = 64 << 10, PAGE = 0x1000 };
/* A translated function keeps in this system's stack what the original had in registers: it needs more than the
 * original did, and only the thread's own stack size says how deep it goes. */
#define HOST_STACK(guest) ((((size_t)(guest) * 2 + (1 << 20)) + PAGE - 1) & ~(size_t)(PAGE - 1))

typedef struct {
    uint32_t magic;
    int detached, policy, priority, inherit;
    uint64_t stack, guard, affinity;
} Attributes;

typedef struct Thread {
    X64Ctx ctx;
    uint64_t entry, argument, result;
    uint64_t (*work)(X64Ctx *ctx, void *argument); /* instead of entry, for the ones that this folder starts */
    void *work_argument;
    pthread_t host;
    uint64_t host_number; /* for host_thread_time */
    Attributes attributes;
    char name[32];
    int ready, detached, finished, joined; /* ready: `host` is written, and it may run */
    int32_t error;
    void *tls, *stack, *values[KEYS];
    jmp_buf leave;
    /* What it waits for, for the report. Other threads read it without care: it is only text for a person. */
    const char *volatile waits;
    const void *volatile waits_object;
    char waits_name[32];
    uint64_t waits_since;
    struct { const char *kind; uint64_t time, told; } waited[WAITS]; /* in all, by kind */
    Pace pace;
    struct Thread *next;
} Thread;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static Thread *threads; /* they stay here after the end: the program may still ask about them */
static struct { int used; uint64_t destructor; } keys[KEYS];
static _Thread_local Thread *current;
static _Thread_local int32_t other_error; /* of a thread that is not the program's */
static const X64Image *image;
static uint8_t *image_memory;
/* The first one of the program, whose frames are told apart (pace.h), and how many were sent to the video card */
static Thread *main_thread;
static uint64_t sent;
static Attributes const usual = {ATTRIBUTES, 0, 1, 700, 4, GUEST_STACK, PAGE, 0x7f};

void guest_thread_image(const X64Image *new_image, uint8_t *memory) { image = new_image; image_memory = memory; }
X64Ctx *guest_context(void) { return current ? &current->ctx : NULL; }
bool guest_thread_stack(uint64_t *low, uint64_t *high) {
    if (!current) return false;
    *low = (uint64_t)(uintptr_t)current->stack;
    *high = *low + current->attributes.stack;
    return true;
}
int32_t *runtime_errno(void) { return current ? &current->error : &other_error; }
void *runtime_thread_self(void) { return current; }

static void end_of_frame(void) {
    const uint64_t frame = __atomic_load_n(&sent, __ATOMIC_ACQUIRE);
    if (pace_ended(&current->pace, frame)) pace_frame(&current->pace, frame, now_ns(), host_thread_time(current->host_number));
}
void guest_thread_sent(void) {
    __atomic_fetch_add(&sent, 1, __ATOMIC_RELEASE);
    if (current && current == main_thread) end_of_frame();
}
void runtime_wait_begin(const char *kind, const void *object, const char *name, const void *const *owner, uintptr_t frame) {
    (void)owner; (void)frame;
    if (!current) return;
    if (current == main_thread) end_of_frame(); /* it always waits for something in a frame */
    current->waits_object = object;
    snprintf(current->waits_name, sizeof current->waits_name, "%s", name ? name : "");
    current->waits_since = now_ns();
    current->waits = kind;
}
void runtime_wait_end(void) {
    if (!current || !current->waits) return;
    int i = 0;
    while (i < WAITS - 1 && current->waited[i].kind && current->waited[i].kind != current->waits) ++i; /* the last one takes the rest */
    current->waited[i].kind = current->waits;
    const uint64_t time = now_ns() - current->waits_since;
    current->waited[i].time += time;
    const bool sleep = !strcmp(current->waits, "sleep");
    current->pace.waited[sleep ? PACE_SLEEP : !strcmp(current->waits, "event flag") ? PACE_FLAG : PACE_OTHER] += time;
    /* The address that a call leaves in the stack of the program: where it goes on after this */
    if (sleep)
        pace_slept(&current->pace, X64_M64(current->ctx.rsp) - (uintptr_t)image_memory, (uint64_t)(uintptr_t)current->waits_object * 1000, time);
    current->waits = NULL;
}
void guest_thread_waits(uint64_t frames) {
    if (!frames || pthread_mutex_trylock(&lock)) return;
    const double each = 1e-6 / (double)frames;
    printf("esperas, ms por quadro:");
    for (Thread *t = threads; t; t = t->next) {
        bool named = false;
        for (int i = 0; i < WAITS && t->waited[i].kind && !t->finished; ++i) {
            const uint64_t time = t->waited[i].time, now = time - t->waited[i].told;
            t->waited[i].told = time;
            if ((double)now * each < (t->next ? 1 : .05)) continue; /* the last one is the main one: also what is short */
            printf(" %s%s %.1f", named ? "" : t->name, named ? "," : ":", (double)now * each);
            printf(" %s", t->waited[i].kind);
            named = true;
        }
        if (named) printf(";");
    }
    printf("\n");
    static Pace told;
    if (main_thread) pace_tell(main_thread->name, &main_thread->pace, &told);
    pthread_mutex_unlock(&lock);
}

/* The program gives a handle, which may be of something that no longer exists */
static Thread *find(const void *handle) {
    pthread_mutex_lock(&lock);
    Thread *t = threads;
    while (t && t != handle) t = t->next;
    pthread_mutex_unlock(&lock);
    return t;
}

static void run_destructors(Thread *t) {
    for (int round = 0, again = 1; again && round < DESTRUCTOR_ROUNDS; ++round) {
        again = 0;
        for (int i = 0; i < KEYS; ++i) {
            const uint64_t value = (uint64_t)(uintptr_t)t->values[i], destructor = keys[i].used ? keys[i].destructor : 0;
            t->values[i] = NULL;
            if (!value || !destructor) continue;
            x64_call(&t->ctx, destructor, 1, &value);
            again = 1;
        }
    }
}

static void *run(void *argument) {
    Thread *t = argument;
    while (!__atomic_load_n(&t->ready, __ATOMIC_ACQUIRE)) sched_yield();
    current = t;
    t->host_number = host_thread(t->attributes.priority, t->name);
    x64_enter(&t->ctx);
    if (!setjmp(t->leave)) t->result = t->work ? t->work(&t->ctx, t->work_argument) : x64_call(&t->ctx, t->entry, 1, &t->argument);
    if (!setjmp(t->leave)) run_destructors(t); /* one of them may end the thread too */
    x64_leave(&t->ctx);
    pthread_mutex_lock(&lock); /* guest_thread_report looks at the stack */
    free(t->tls);
    free(t->stack);
    t->tls = t->stack = NULL;
    t->finished = 1;
    pthread_mutex_unlock(&lock);
    current = NULL;
    return NULL;
}

/* aligned_alloc wants a whole number of alignments, and Windows does not have it */
static void *aligned(size_t alignment, size_t size, void **block) {
    *block = malloc(size + alignment);
    return *block ? (void *)(((uintptr_t)*block + alignment - 1) & ~(alignment - 1)) : NULL;
}

static Thread *prepare(const Attributes *attributes, const char *name) {
    Thread *t = calloc(1, sizeof *t);
    if (!t) return NULL;
    t->attributes = *attributes;
    if (t->attributes.stack < GUEST_STACK_LEAST) t->attributes.stack = GUEST_STACK_LEAST;
    t->detached = attributes->detached;
    snprintf(t->name, sizeof t->name, "%s", name ? name : "");
    const size_t alignment = image->tls_align > 64 ? (size_t)image->tls_align : 64;
    void *tls = aligned(alignment, (size_t)image->tls_size + X64_TLS_HEAD, &t->tls);
    t->stack = malloc(t->attributes.stack);
    if (!tls || !t->stack) { free(t->tls); free(t->stack); free(t); return NULL; }
    x64_image_thread(image, image_memory, &t->ctx, tls, (uint8_t *)t->stack + t->attributes.stack);
    if (current) { /* FreeBSD gives a new thread the modes of who creates it */
        t->ctx.mxcsr = current->ctx.mxcsr;
        t->ctx.fpu.control = current->ctx.fpu.control;
    }
    return t;
}

/* The Switch has no pthread_detach, so a thread that no one will wait for is only marked. When another one starts, the
 * marked ones that ended give their stacks back. */
static void collect(void) {
    for (;;) {
        pthread_mutex_lock(&lock);
        Thread *t = threads;
        while (t && !(t->finished && t->detached && !t->joined)) t = t->next;
        if (t) t->joined = 1;
        pthread_mutex_unlock(&lock);
        if (!t) return;
        pthread_join(t->host, NULL);
    }
}

static int start(Thread *t) {
    collect();
    pthread_mutex_lock(&lock);
    t->next = threads;
    threads = t;
    pthread_mutex_unlock(&lock);
    pthread_attr_t host;
    pthread_attr_init(&host);
    pthread_attr_setstacksize(&host, HOST_STACK(t->attributes.stack));
    const int error = pthread_create(&t->host, &host, run, t);
    pthread_attr_destroy(&host);
    if (!error) {
        __atomic_store_n(&t->ready, 1, __ATOMIC_RELEASE);
        return 0;
    }
    pthread_mutex_lock(&lock);
    Thread **link = &threads;
    while (*link != t) link = &(*link)->next;
    *link = t->next;
    pthread_mutex_unlock(&lock);
    free(t->tls); free(t->stack); free(t);
    return error;
}

bool guest_thread_start(const char *name, uint64_t (*work)(X64Ctx *ctx, void *argument), void *argument) {
    Attributes attributes = usual;
    attributes.detached = 1;
    Thread *t = prepare(&attributes, name);
    if (!t) return false;
    t->work = work;
    t->work_argument = argument;
    return !start(t);
}
uint64_t guest_thread_main(uint64_t (*work)(X64Ctx *ctx, void *argument)) {
    Attributes attributes = usual;
    attributes.stack = 4 << 20;
    Thread *t = prepare(&attributes, "principal");
    if (!t) boot_stop("sem memória para a primeira thread");
    t->work = work;
    main_thread = t;
    const int error = start(t);
    if (error) boot_stop("a primeira thread não começou (erro %d)", error);
    pthread_join(t->host, NULL);
    t->joined = 1;
    return t->result;
}

void guest_thread_leave(uint64_t result) {
    current->result = result;
    longjmp(current->leave, 1);
}

void guest_thread_report(void (*describe)(const X64Ctx *ctx)) {
    /* Who calls may have stopped with the lock in its hands */
    bool locked = false;
    for (int i = 0; i < 50 && !(locked = pthread_mutex_trylock(&lock) == 0); ++i) nanosleep(&(struct timespec){0, 10000000}, NULL);
    int finished = 0;
    for (const Thread *t = threads; t; t = t->next) {
        const char *waits = t->waits;
        if (t->finished) { ++finished; continue; }
        printf("thread '%s': %s", t->name, t == current ? "esta" : waits ? "espera " : "rodando");
        if (t != current && waits) printf("%s '%s' %p", waits, t->waits_name, t->waits_object);
        if (t->host_number) printf("; %.1f s de processador", (double)host_thread_time(t->host_number) / 1e9);
        printf("\n");
        describe(&t->ctx);
    }
    printf("threads que já terminaram: %d\n", finished);
    if (locked) pthread_mutex_unlock(&lock);
}
void runtime_thread_report(void) {} /* boot_report says more */

/* ---- What the program calls ---- */
static Attributes *attributes_of(Attributes **handle) {
    return handle && *handle && (*handle)->magic == ATTRIBUTES ? *handle : NULL;
}
static ABI int32_t attr_init(Attributes **out) {
    if (!out) return ERROR(INVALID);
    Attributes *a = malloc(sizeof *a);
    if (!a) return ERROR(NO_MEMORY);
    *a = usual;
    *out = a;
    return 0;
}
static ABI int32_t attr_destroy(Attributes **handle) {
    Attributes *a = attributes_of(handle);
    if (!a) return ERROR(INVALID);
    a->magic = 0;
    free(a);
    *handle = NULL;
    return 0;
}
static ABI int32_t attr_get(void *thread, Attributes **handle) {
    Attributes *a = attributes_of(handle);
    if (!a || !thread) return ERROR(INVALID);
    const Thread *t = find(thread);
    if (!t) return ERROR(NOT_FOUND);
    *a = t->attributes;
    a->detached = t->detached;
    return 0;
}
/* Each one of these changes a field when the value is good */
#define SETTER(name, type, field, good) \
    static ABI int32_t name(Attributes **handle, type value) { \
        Attributes *a = attributes_of(handle); \
        if (!a || !(good)) return ERROR(INVALID); \
        a->field = value; \
        return 0; \
    }
SETTER(attr_set_detached, int, detached, value == 0 || value == 1)
SETTER(attr_set_policy, int, policy, value >= 1 && value <= 3)
SETTER(attr_set_inherit, int, inherit, value == 0 || value == 4)
SETTER(attr_set_stack, uint64_t, stack, value >= 16384)
SETTER(attr_set_guard, uint64_t, guard, 1)
SETTER(attr_set_affinity, uint64_t, affinity, 1)
static ABI int32_t attr_set_priority(Attributes **handle, const int *value) {
    Attributes *a = attributes_of(handle);
    if (!a || !value) return ERROR(INVALID);
    a->priority = *value;
    return 0;
}
static ABI int32_t attr_get_affinity(Attributes **handle, uint64_t *value) {
    const Attributes *a = attributes_of(handle);
    if (!a || !value) return ERROR(INVALID);
    *value = a->affinity;
    return 0;
}

static ABI int32_t thread_create(Thread **out, Attributes **handle, uint64_t entry, uint64_t argument, const char *name) {
    if (!out || !entry || (handle && !attributes_of(handle))) return ERROR(INVALID);
    Thread *t = prepare(handle ? *handle : &usual, name ? name : "sem nome");
    if (!t) return ERROR(NO_MEMORY);
    t->entry = entry;
    t->argument = argument;
    printf("thread '%s' criada: pilha de %llu KiB, prioridade %d\n", t->name, (unsigned long long)t->attributes.stack >> 10,
           t->attributes.priority);
    *out = t; /* before it runs: it may look at its own handle */
    const int error = start(t);
    if (!error) return 0;
    *out = NULL;
    printf("a thread não começou: erro %d\n", error);
    return ERROR(AGAIN);
}
static ABI int32_t thread_join(Thread *handle, uint64_t *result) {
    Thread *t = find(handle);
    if (!t || t->work) return ERROR(NOT_FOUND);
    if (t == current) return ERROR(DEADLOCK);
    if (t->detached || __atomic_exchange_n(&t->joined, 1, __ATOMIC_ACQ_REL)) return ERROR(INVALID);
    runtime_wait_begin("o fim da thread", t, t->name, NULL, 0);
    pthread_join(t->host, NULL);
    runtime_wait_end();
    if (result) *result = t->result;
    return 0;
}
static ABI int32_t thread_detach(Thread *handle) {
    Thread *t = find(handle);
    if (!t) return ERROR(NOT_FOUND);
    if (t->work || t->joined || __atomic_exchange_n(&t->detached, 1, __ATOMIC_ACQ_REL)) return ERROR(INVALID);
    return 0;
}
static ABI _Noreturn void thread_exit(uint64_t result) {
    if (!current) boot_stop("scePthreadExit fora de uma thread do programa");
    guest_thread_leave(result);
}
static ABI void *thread_self(void) { return current; }
static ABI int32_t thread_equal(const void *a, const void *b) { return a == b; }
static ABI int32_t thread_yield(void) { sched_yield(); return 0; }
/* Priorities and cores are only kept: this system shares the time among all the threads */
static ABI int32_t thread_set_priority(Thread *handle, int value) {
    Thread *t = find(handle);
    if (!t) return ERROR(NOT_FOUND);
    if (t->attributes.priority != value) printf("thread '%s': prioridade %d passa a %d (só anotada)\n", t->name, t->attributes.priority, value);
    t->attributes.priority = value;
    return 0;
}
static ABI int32_t thread_get_priority(Thread *handle, int *value) {
    const Thread *t = find(handle);
    if (!t) return ERROR(NOT_FOUND);
    if (!value) return ERROR(INVALID);
    *value = t->attributes.priority;
    return 0;
}
static ABI int32_t thread_set_affinity(Thread *handle, uint64_t value) {
    Thread *t = find(handle);
    if (!t) return ERROR(NOT_FOUND);
    t->attributes.affinity = value;
    return 0;
}
static ABI int32_t thread_get_affinity(Thread *handle, uint64_t *value) {
    const Thread *t = find(handle);
    if (!t) return ERROR(NOT_FOUND);
    if (!value) return ERROR(INVALID);
    *value = t->attributes.affinity;
    return 0;
}
static ABI int32_t *thread_error(void) { return runtime_errno(); }

/* These two keep addresses of functions of the program, which only x64_call knows how to call */
static ABI int32_t thread_once(int32_t *state, uint64_t routine) {
    if (!state || !routine || !current) return ERROR(INVALID);
    for (unsigned turns = 0;; ++turns) {
        int32_t now = __atomic_load_n(state, __ATOMIC_ACQUIRE);
        if (now == 1) return 0;
        if (now == 0 && __atomic_compare_exchange_n(state, &now, 2, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            x64_call(&current->ctx, routine, 0, NULL);
            __atomic_store_n(state, 1, __ATOMIC_RELEASE);
            return 0;
        }
        if (turns < 8) sched_yield();
        else nanosleep(&(struct timespec){0, 100000}, NULL);
    }
}
static ABI int32_t key_create(uint32_t *key, uint64_t destructor) {
    if (!key) return ERROR(INVALID);
    int32_t result = ERROR(AGAIN);
    pthread_mutex_lock(&lock);
    for (uint32_t i = 0; i < KEYS; ++i) {
        if (keys[i].used) continue;
        for (Thread *t = threads; t; t = t->next) t->values[i] = NULL; /* of the last one with this number */
        keys[i].used = 1;
        keys[i].destructor = destructor;
        *key = i;
        result = 0;
        break;
    }
    pthread_mutex_unlock(&lock);
    return result;
}
static ABI int32_t key_delete(uint32_t key) {
    pthread_mutex_lock(&lock);
    const bool good = key < KEYS && keys[key].used;
    if (good) keys[key].used = 0;
    pthread_mutex_unlock(&lock);
    return good ? 0 : ERROR(INVALID);
}
static ABI int32_t key_set(uint32_t key, void *value) {
    if (key >= KEYS || !keys[key].used || !current) return ERROR(INVALID);
    current->values[key] = value;
    return 0;
}
static ABI void *key_get(uint32_t key) { return key < KEYS && current ? current->values[key] : NULL; }

/* Only the ones that the game imports */
/* The ones of src/, which know nothing of who tells the waits. To set one also counts: it has a lock. */
static ABI int32_t wait_flag(VictoryEventFlag *flag, uint64_t pattern, uint32_t mode, uint64_t *result, uint32_t *microseconds) {
    runtime_wait_begin("event flag", flag, NULL, NULL, 0);
    const int32_t error = ef_wait(flag, pattern, mode, result, microseconds);
    runtime_wait_end();
    return error;
}
static ABI int32_t set_flag(VictoryEventFlag *flag, uint64_t bits) {
    runtime_wait_begin("event flag", flag, NULL, NULL, 0);
    const int32_t error = ef_set(flag, bits);
    runtime_wait_end();
    return error;
}

const GuestExport guest_thread_exports[] = {
    GUEST_EXPORT("sceKernelWaitEventFlag", wait_flag), GUEST_EXPORT("sceKernelSetEventFlag", set_flag),
    GUEST_EXPORT("scePthreadAttrInit", attr_init), GUEST_EXPORT("scePthreadAttrDestroy", attr_destroy),
    GUEST_EXPORT("scePthreadAttrGet", attr_get), GUEST_EXPORT("scePthreadAttrGetaffinity", attr_get_affinity),
    GUEST_EXPORT("scePthreadAttrSetaffinity", attr_set_affinity), GUEST_EXPORT("scePthreadAttrSetdetachstate", attr_set_detached),
    GUEST_EXPORT("scePthreadAttrSetguardsize", attr_set_guard), GUEST_EXPORT("scePthreadAttrSetinheritsched", attr_set_inherit),
    GUEST_EXPORT("scePthreadAttrSetschedparam", attr_set_priority), GUEST_EXPORT("scePthreadAttrSetschedpolicy", attr_set_policy),
    GUEST_EXPORT("scePthreadAttrSetstacksize", attr_set_stack), GUEST_EXPORT("scePthreadCreate", thread_create),
    GUEST_EXPORT("scePthreadJoin", thread_join), GUEST_EXPORT("scePthreadDetach", thread_detach),
    GUEST_EXPORT("scePthreadExit", thread_exit), GUEST_EXPORT("scePthreadSelf", thread_self),
    GUEST_EXPORT("scePthreadEqual", thread_equal), GUEST_EXPORT("scePthreadYield", thread_yield),
    GUEST_EXPORT("scePthreadSetprio", thread_set_priority), GUEST_EXPORT("scePthreadGetprio", thread_get_priority),
    GUEST_EXPORT("scePthreadSetaffinity", thread_set_affinity), GUEST_EXPORT("scePthreadGetaffinity", thread_get_affinity),
    GUEST_EXPORT("__error", thread_error), GUEST_EXPORT("scePthreadOnce", thread_once),
    GUEST_EXPORT("scePthreadKeyCreate", key_create), GUEST_EXPORT("scePthreadKeyDelete", key_delete),
    GUEST_EXPORT("scePthreadSetspecific", key_set), GUEST_EXPORT("scePthreadGetspecific", key_get), {NULL, NULL}};
uintptr_t runtime_thread_resolve(const char *name) { (void)name; return 0; } /* boot.c looks in the table first */
