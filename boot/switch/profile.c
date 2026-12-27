/* SPDX-License-Identifier: GPL-2.0-or-later
 * Where the processor's time goes while a program runs. 200 times a second the busiest threads stop for an instant, and
 * where each one was is counted, for each thread: the function, if it is of the translated program, and 16 bytes of the
 * code around it. It also says how many of those were waiting in a memory barrier (recomp/order.py), and which threads were working at the
 * same time as another one. Only numbers leave from here.
 *
 * And of the stores that wait in a barrier it says in what memory they are: some kinds of it may not need to wait.
 * And what the first thread does while the other busy one of the program does not work: a frame cannot be shorter than the
 * work of that one and this together.
 *
 * It also puts the busy threads of the program ahead of the ones that are not (host_thread, in host.c), and gives a core to
 * each of the three busiest (cores.h). */
#include "profile.h"
#include "access.h"
#include "cores.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

enum { THREADS = 128, CHOSEN = 4, KINDS = 4, PLACES = 1 << 15, WRITTEN = 400 };
enum { FUNCTION = 1, OWN, INSIDE, ALONE }; /* INSIDE: 16 bytes of a function of the program, which is also counted as one. ALONE: a function too, only when the other thread did not work */
enum { OWN_STACK, OTHER_STACK, DIRECT, COMMANDS, READ, VIDEO, FLEXIBLE, IMAGE, OTHER, UNKNOWN, WHERES };
typedef struct {
    Handle handle;
    char name[32];
    u64 chosen_ticks, told_ticks;
    s32 usual; /* its priority from host_thread */
    bool helper;
    uint64_t stack, stack_end; /* of the program */
    uint32_t stores[2][WHERES]; /* the ones that wait for the stores before them, and for the loads too */
    uint32_t function, alone, alone_barriers, alone_stores; /* the last function it was seen in, if this turn it was in one; and without the other one: turns, and in a barrier or near one before a store */
    bool in_barrier, near_store;
    uint32_t seen, waiting, translated, barriers[KINDS]; /* by kind: a load that the rest waits for, and DMB of loads, of stores and of all */
} Watched;
typedef struct { uint64_t key; uint32_t count, barriers; } Place; /* key: one of those, the thread, and the offset or the number of the function */
#define KEY(kind, thread, value) ((uint64_t)(kind) << 40 | (uint64_t)(thread) << 32 | (uint32_t)(value))
extern char _start[];
static Mutex lock; /* who has it stops nobody */
static Watched threads[THREADS];
static int thread_count, chosen[CHOSEN], chosen_count;
static Place places[PLACES], heavy[PLACES];
static int first_one = -1, other_one = -1; /* the thread that starts the program, and the busiest of the others that are translated */
static uint32_t lost, turns, together[THREADS][THREADS]; /* in how many turns both were working. [i][i]: that one */
static X64Function *functions; /* in the order of their code: each one twice, as the one that takes everything from the context too */
static size_t function_count;
static uintptr_t code_end;
static const X64Image *image_shown;
static uint64_t image_at;

static u64 own_ticks; /* of the thread that looks at the others */
static Handle own_handle;

static u64 ticks_of(Handle handle) {
    u64 ticks = 0;
    return R_SUCCEEDED(svcGetInfo(&ticks, InfoType_ThreadTickCount, handle, TickCountInfo_Total)) ? ticks : 0;
}
void profile_thread(uint32_t handle, const char *name, bool helper) {
    mutexLock(&lock);
    if (thread_count < THREADS) {
        Watched *w = &threads[thread_count++];
        *w = (Watched){.handle = handle, .usual = USUAL_PRIORITY, .helper = helper};
        svcGetThreadPriority(&w->usual, handle);
        guest_thread_stack(&w->stack, &w->stack_end);
        const X64Ctx *const ctx = guest_context();
        if (ctx) image_at = ctx->image_base;
        snprintf(w->name, sizeof w->name, "%s", name);
        if (first_one < 0 && w->stack) first_one = thread_count - 1;
        w->chosen_ticks = w->told_ticks = ticks_of(handle);
    }
    mutexUnlock(&lock);
}

static void add(Place *table, uint64_t key, uint32_t count, uint32_t barriers) {
    uint32_t at = (uint32_t)(key * UINT64_C(0x9e3779b97f4a7c15) >> 49);
    for (int i = 0; i < 64; ++i, at = (at + 1) % PLACES) {
        if (table[at].key && table[at].key != key) continue;
        table[at].key = key;
        table[at].count += count;
        table[at].barriers += barriers;
        return;
    }
    lost += count;
}
static int barrier_of(uint32_t code) { /* its kind, or -1 */
    if ((code & 0x3ffffc00) == 0x08dffc00) return 0; /* LDAR */
    return (code & 0xfffff0ff) != 0xd50330bf ? -1 : (code >> 8 & 3) == 1 ? 1 : (code >> 8 & 3) == 2 ? 2 : 3;
}
static int where(const Watched *w, uint64_t address) { /* with the lock */
    if (address - w->stack < w->stack_end - w->stack) return OWN_STACK;
    for (int i = 0; i < thread_count; ++i) if (address - threads[i].stack < threads[i].stack_end - threads[i].stack) return OTHER_STACK;
    if (image_shown && address - image_at < image_shown->size) return IMAGE;
    return (const int[]){[MEMORY_OTHER] = OTHER, [MEMORY_DIRECT] = DIRECT, [MEMORY_VIDEO] = VIDEO, [MEMORY_FLEXIBLE] = FLEXIBLE,
                         [MEMORY_COMMANDS] = COMMANDS, [MEMORY_READ] = READ}[guest_memory_kind(address)];
}
static void note_store(Watched *w, const ThreadContext *context) { /* with the lock */
    uint64_t x[32], address;
    bool loads = false;
    for (int i = 0; i < 29; ++i) x[i] = context->cpu_gprs[i].x;
    x[29] = context->fp, x[30] = context->lr, x[31] = context->sp;
    const uint32_t *const at = (const uint32_t *)context->pc.x;
    int kind = -1;
    if (access_after_barrier(at, x, &loads, &address)) kind = where(w, address);
    else for (int i = -2; i < 2 && kind < 0; ++i) if (access_is_dmb(at[i], &loads)) kind = UNKNOWN;
    w->near_store = kind >= 0;
    if (kind >= 0) ++w->stores[loads][kind];
}
static bool note(Watched *w, const ThreadContext *context) { /* with the lock. True: it was working */
    const u64 pc = context->pc.x;
    w->function = 0;
    w->near_store = false;
    if (pc < (uintptr_t)_start + 16 || pc >= code_end - 32 || pc & 3) { ++w->waiting; return false; }
    const uint32_t *const at = (const uint32_t *)pc;
    const uint32_t svc = 0xd4000001, mask = 0xffe0001f;
    if ((at[0] & mask) == svc || (at[-1] & mask) == svc) { ++w->waiting; return false; } /* in the system: it says one or the other */
    ++w->seen;
    const int kind = barrier_of(at[0]);
    const bool barrier = kind >= 0;
    w->in_barrier = barrier;
    if (barrier) ++w->barriers[kind];
    size_t low = 0, high = function_count;
    while (low < high) {
        const size_t middle = (low + high) / 2;
        if ((uintptr_t)functions[middle].run <= pc) low = middle + 1; else high = middle;
    }
    const uint32_t around = (uint32_t)(pc - (uintptr_t)_start) & ~15u;
    if (low && low < function_count) {
        ++w->translated;
        w->function = (uint32_t)low;
        note_store(w, context);
        add(places, KEY(FUNCTION, w - threads, low - 1), 1, barrier);
        add(places, KEY(INSIDE, w - threads, around), 1, barrier);
    } else add(places, KEY(OWN, w - threads, around), 1, barrier);
    return true;
}
static void choose(void) { /* with the lock: the ones that worked most since the last time */
    u64 most[CHOSEN] = {0};
    chosen_count = 0;
    for (int i = 0; i < thread_count; ++i) {
        const u64 now = ticks_of(threads[i].handle), spent = now > threads[i].chosen_ticks ? now - threads[i].chosen_ticks : 0;
        threads[i].chosen_ticks = now;
        if (spent < armNsToTicks(5000000)) continue;
        int at = chosen_count < CHOSEN ? chosen_count++ : CHOSEN;
        for (; at && most[at - 1] < spent; --at) if (at < CHOSEN) most[at] = most[at - 1], chosen[at] = chosen[at - 1];
        if (at < CHOSEN) most[at] = spent, chosen[at] = i;
    }
}
static void *sample(void *unused) {
    (void)unused;
    u64 cores = 0;
    svcGetInfo(&cores, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0);
    if (cores) svcSetThreadCoreMask(CUR_THREAD_HANDLE, -1, (u32)cores);
    svcSetThreadPriority(CUR_THREAD_HANDLE, 0x2c);
    __atomic_store_n(&own_handle, threadGetCurHandle(), __ATOMIC_RELEASE);
    static ThreadContext contexts[CHOSEN];
    for (unsigned turn = 0;; ++turn) {
        svcSleepThread(4900000);
        mutexLock(&lock);
        if (turn % 50 == 0) choose();
        const int count = chosen_count;
        Handle handles[CHOSEN];
        for (int i = 0; i < count; ++i) handles[i] = threads[chosen[i]].handle;
        mutexUnlock(&lock);
        bool good[CHOSEN];
        for (int i = 0; i < count; ++i) { /* between the two, nothing that another thread may have locked */
            if (R_FAILED(svcSetThreadActivity(handles[i], ThreadActivity_Paused))) { good[i] = false; continue; }
            good[i] = R_SUCCEEDED(svcGetThreadContext3(&contexts[i], handles[i]));
            svcSetThreadActivity(handles[i], ThreadActivity_Runnable);
        }
        mutexLock(&lock);
        /* `chosen` only changes in this thread */
        for (int i = 0; i < count; ++i) good[i] = good[i] && note(&threads[chosen[i]], &contexts[i]);
        for (int i = 0; i < count; ++i) for (int k = 0; k < count; ++k) together[chosen[i]][chosen[k]] += good[i] && good[k];
        ++turns;
        bool first = false, other = false;
        for (int i = 0; i < count; ++i) first |= good[i] && chosen[i] == first_one, other |= good[i] && chosen[i] == other_one;
        if (first && !other && other_one >= 0) {
            Watched *const w = &threads[first_one];
            ++w->alone;
            w->alone_barriers += w->in_barrier;
            w->alone_stores += w->near_store;
            if (w->function) add(places, KEY(ALONE, first_one, w->function - 1), 1, w->in_barrier || w->near_store);
        }
        own_ticks = ticks_of(threadGetCurHandle());
        mutexUnlock(&lock);
    }
    return NULL;
}

static int by_code(const void *a, const void *b) {
    const uintptr_t x = (uintptr_t)((const X64Function *)a)->run, y = (uintptr_t)((const X64Function *)b)->run;
    return (x > y) - (x < y);
}
void profile_start(const X64Image *image) {
    u32 setting = 0;
    const ApmPerformanceMode mode = appletGetPerformanceMode();
    if (R_SUCCEEDED(apmGetPerformanceConfiguration(mode, &setting))) printf("console: modo %s, configuração %#x\n", mode == ApmPerformanceMode_Boost ? "na TV" : "portátil", setting);
    if (!envIsSyscallHinted(0x34) || !envIsSyscallHinted(0x35)) puts("avisos entre threads: este atalho não tem a chamada rápida"); /* src/event_flag.c */
    if (!envIsSyscallHinted(0x32) || !envIsSyscallHinted(0x33)) { puts("processador: este atalho não deixa medir"); return; }
    MemoryInfo code;
    u32 page;
    if (R_FAILED(svcQueryMemory(&code, &page, (u64)_start))) return;
    code_end = code.addr + code.size;
    mutexLock(&lock);
    image_shown = image;
    mutexUnlock(&lock);
    function_count = *image->function_count;
    functions = malloc(2 * function_count * sizeof *functions);
    if (!functions) return;
    for (size_t i = 0; i < function_count; ++i) {
        const X64Function *const f = &image->functions[i];
        functions[2 * i] = *f;
        functions[2 * i + 1] = (X64Function){.rva = f->rva, .run = (X64Func)f->code};
    }
    function_count *= 2;
    qsort(functions, function_count, sizeof *functions, by_code);
    pthread_t thread;
    if (!pthread_create(&thread, NULL, sample, NULL)) pthread_detach(thread);
}

static int by_count(const void *a, const void *b) {
    const uint32_t x = ((const Place *)a)->count, y = ((const Place *)b)->count;
    return (x < y) - (x > y);
}
static void save(const char *name) {
    static Place order[PLACES];
    memcpy(order, heavy, sizeof order);
    qsort(order, PLACES, sizeof *order, by_count);
    unsigned long long all = 0, barriers = 0, translated = 0;
    for (int i = 0; i < PLACES; ++i) {
        if (order[i].key >> 40 >= INSIDE) continue; /* it is in its function */
        all += order[i].count, barriers += order[i].barriers;
        if (order[i].key >> 40 == FUNCTION) translated += order[i].count;
    }
    FILE *file = fopen(name, "w");
    if (!file) return;
    fprintf(file, "%llu amostras, %llu no programa traduzido, %llu em barreiras, %u sem lugar\n", all, translated, barriers, lost);
    int left[] = {WRITTEN, WRITTEN, WRITTEN / 2};
    for (int i = 0; i < PLACES && order[i].count; ++i) {
        const Place *p = &order[i];
        const int kind = (int)(p->key >> 40);
        const uint32_t value = (uint32_t)p->key;
        int *const more = &left[kind == INSIDE ? 1 : kind == ALONE ? 2 : 0];
        if (!*more) continue;
        --*more;
        fprintf(file, "%s %#llx %u %u %s\n", kind == FUNCTION ? "traduzido" : kind == OWN ? "nosso" : kind == ALONE ? "sozinha" : "dentro",
                kind == FUNCTION || kind == ALONE ? (unsigned long long)functions[value].rva : value, p->count, p->barriers, threads[p->key >> 32 & 0xff].name);
    }
    fclose(file);
}
static void put_in_order(const Watched *last, int count, u64 passed) { /* with the lock. last: what each one worked until now */
    static Share shares[THREADS];
    static uint32_t looks_from;
    static char told[160];
    u64 allowed = 0;
    svcGetInfo(&allowed, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0);
    if (!(uint32_t)allowed) return;
    Share before[THREADS];
    memcpy(before, shares, sizeof before);
    for (int i = 0; i < count; ++i) shares[i].busy = last[i].told_ticks, shares[i].usual = threads[i].usual, shares[i].helper = threads[i].helper;
    share_cores(shares, count, passed, (uint32_t)allowed);
    char text[sizeof told] = "";
    uint32_t left = (uint32_t)allowed;
    for (int turn = 0; turn < 2; ++turn) /* first the ones that leave a core, and then who gets it */
        for (int i = 0; i < count; ++i) {
            const Share *const s = &shares[i];
            if (s->own != turn) continue;
            if (s->now != before[i].now) svcSetThreadPriority(threads[i].handle, (u32)s->now);
            if (s->cores != before[i].cores && (before[i].cores || s->cores != (uint32_t)allowed))
                /* the helpers in turns, so that they do not wait for each other in one core */
                svcSetThreadCoreMask(threads[i].handle, s->own || (s->helper && i & 1) ? __builtin_ctz(s->cores) : 31 - __builtin_clz(s->cores), s->cores);
            if (!s->own) continue;
            left &= ~s->cores;
            const size_t at = strlen(text);
            snprintf(text + at, sizeof text - at, "%s %s no %d", at ? "," : "", threads[i].name, __builtin_ctz(s->cores));
        }
    const Handle own = __atomic_load_n(&own_handle, __ATOMIC_ACQUIRE);
    if (own && left != looks_from) {
        svcSetThreadCoreMask(own, 31 - __builtin_clz(left), left);
        svcSetThreadCoreMask(CUR_THREAD_HANDLE, 31 - __builtin_clz(left), left); /* the one of main.c, which calls this */
    }
    looks_from = left;
    if (strcmp(told, text) != 0) printf("núcleos próprios:%s\n", *text ? text : " nenhum");
    memcpy(told, text, sizeof told);
}
void profile_report(uint64_t frames, const char *file) {
    static u64 before, frames_before, own_before;
    static Watched copy[THREADS];
    static Place now_places[PLACES];
    static uint32_t both[THREADS][THREADS];
    if (!functions) return;
    const u64 now = armGetSystemTick(), passed = now - before, new_frames = frames - frames_before;
    const bool first = !before;
    before = now;
    frames_before = frames;
    mutexLock(&lock);
    const int count = thread_count;
    for (int i = 0; i < count; ++i) {
        Watched *w = &threads[i];
        copy[i] = *w;
        const u64 ticks = ticks_of(w->handle);
        copy[i].told_ticks = ticks > w->told_ticks ? ticks - w->told_ticks : 0;
        w->told_ticks = ticks;
        w->seen = w->waiting = w->translated = w->alone = w->alone_barriers = w->alone_stores = 0;
        memset(w->barriers, 0, sizeof w->barriers);
        memset(w->stores, 0, sizeof w->stores);
    }
    const int other_before = other_one;
    other_one = -1;
    for (int i = 0; i < count; ++i)
        if (i != first_one && copy[i].stack && copy[i].translated > 50 && (other_one < 0 || copy[i].translated > copy[other_one].translated)) other_one = i;
    memcpy(now_places, places, sizeof places);
    memset(places, 0, sizeof places);
    memcpy(both, together, sizeof both);
    memset(together, 0, sizeof together);
    const uint32_t looked = turns;
    turns = 0;
    const u64 own = own_ticks - own_before;
    own_before = own_ticks;
    put_in_order(copy, count, passed);
    mutexUnlock(&lock);
    if (first || !new_frames) return;
    const double each = 1e-6 * (double)armTicksToNs(1000000) / 1e6 / (double)new_frames; /* ms by frame of a tick */
    u64 total = 0;
    for (int i = 0; i < count; ++i) total += copy[i].told_ticks;
    printf("processador: %.2f núcleos ocupados; ms por quadro (de %.1f; medir, %.2f):", (double)total / (double)passed, (double)passed * each, (double)own * each);
    char text[1600] = "";
    for (int shown = 0; shown < 8; ++shown) {
        int most = 0;
        for (int i = 1; i < count; ++i) if (copy[i].told_ticks > copy[most].told_ticks) most = i;
        Watched *w = &copy[most];
        if ((double)w->told_ticks * each < 0.5) break;
        printf("%s %s #%d %.1f", shown ? ";" : "", w->name, most, (double)w->told_ticks * each);
        const uint32_t *const b = w->barriers;
        if (w->seen > 50) printf(" (traduzido %u%%, barreiras %u%%: leituras %u, depois de ler %u, de gravar %u, dos dois %u)", w->translated * 100 / w->seen,
                                 (b[0] + b[1] + b[2] + b[3]) * 100 / w->seen, b[0] * 100 / w->seen, b[1] * 100 / w->seen, b[2] * 100 / w->seen, b[3] * 100 / w->seen);
        for (int loads = 0; loads < 2 && w->seen > 50 && w->translated > w->seen / 2; ++loads) { /* where the stores that wait go */
            const size_t end = strlen(text);
            int written = snprintf(text + end, sizeof text - end, " %s, %s:", w->name, loads ? "de tudo" : "de gravar");
            for (int i = 0; i < WHERES && written > 0 && end + (size_t)written < sizeof text; ++i)
                written += snprintf(text + end + written, sizeof text - end - (size_t)written, " %s %.1f%%%s",
                                    (const char *const[]){"pilha dela", "de outra", "direta", "comandos", "lida pela placa", "só da placa", "flexível", "programa", "resto", "sem saber"}[i],
                                    w->stores[loads][i] * 100. / w->seen, i + 1 < WHERES ? "," : ";");
        }
        w->told_ticks = 0;
    }
    printf("\n");
    if (*text) printf("gravações que esperam:%s\n", text);
    const double turn = looked ? (double)passed * each / looked : 0; /* ms by frame that each look stands for */
    if (first_one >= 0 && other_before >= 0) {
        const Watched *const w = &copy[first_one];
        printf("%s sem %s: %.1f ms por quadro; em barreiras %.1f, perto de gravações que esperam %.1f\n", w->name, copy[other_before].name,
               w->alone * turn, w->alone_barriers * turn, w->alone_stores * turn);
    }
    printf("ao mesmo tempo, ms por quadro:");
    for (int i = 0; i < count; ++i)
        for (int k = i + 1; k < count; ++k)
            if (both[i][k] * turn >= 1) printf(" %s e %s %.1f;", copy[i].name, copy[k].name, both[i][k] * turn);
    printf("\n");
    const double rate = (double)new_frames * 1e9 / (double)armTicksToNs(passed);
    if (rate < 4 || rate > 29) return; /* what is good already does not count */
    for (int i = 0; i < PLACES; ++i) if (now_places[i].key) add(heavy, now_places[i].key, now_places[i].count, now_places[i].barriers);
    save(file);
}
