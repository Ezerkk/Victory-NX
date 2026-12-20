/* SPDX-License-Identifier: GPL-2.0-or-later
 * See game.h. Gives 0, or the line of the first thing that is not as on the PS4. */
#include "game.h"

#define CHECK(good) do { if (!(good)) return __LINE__; } while (0)
#define ERROR(number) ((int)(0x80020000u | (number)))
#define COUNT(list) (sizeof(list) / sizeof *(list))
enum { THREADS = 6, TURNS = 2000, PAGE = 0x4000 };
PUBLIC const uint64_t guest_parameters[2] = {16, 0x4942524f};

static _Thread_local uint64_t mine = 7;
static Handle mutex, condition;
static uint64_t total, order;

static int same(const char *a, const char *b) {
    while (*a && *a == *b) ++a, ++b;
    return *a == *b;
}

static int memory(void) {
    int64_t place, other;
    char *a = 0, *b = 0;
    CHECK(sceKernelGetDirectMemorySize() == 5056ull << 20);
    CHECK(sceKernelAllocateDirectMemory(0, 5056ll << 20, 100, 0, 0, &place) == ERROR(22));
    CHECK(!sceKernelAllocateDirectMemory(0, 5056ll << 20, 3 * PAGE, 2 << 20, 3, &place));
    CHECK(place % (2 << 20) == 0);
    CHECK(!sceKernelMapDirectMemory((void **)&a, 3 * PAGE, 0x33, 0, place, 2 << 20));
    CHECK((uintptr_t)a % (2 << 20) == 0 && !a[0] && !a[3 * PAGE - 1]);
    a[PAGE] = 5;
    CHECK(!sceKernelMapDirectMemory((void **)&b, PAGE, 0x33, 0, place + PAGE, 0));
    CHECK(b[0] == 5); /* the same memory */
    CHECK(sceKernelMapDirectMemory((void **)&b, PAGE, 0x33, 0, place + 3 * PAGE, 0) == ERROR(22)); /* not allocated */
    CHECK(!sceKernelReleaseDirectMemory(place + PAGE, PAGE)); /* the middle: the rest stays */
    CHECK(!sceKernelAllocateDirectMemory(0, 5056ll << 20, PAGE, 0, 0, &other));
    CHECK(other == place + PAGE);
    CHECK(!sceKernelMapDirectMemory((void **)&b, PAGE, 0x33, 0, other, 0) && !b[0]); /* zeros again */
    CHECK(!sceKernelReleaseDirectMemory(place, 3 * PAGE));
    /* Much more than one chunk, as a game does: only what is touched takes memory */
    CHECK(!sceKernelAllocateDirectMemory(0, 5056ll << 20, 1ull << 30, 0, 0, &place));
    CHECK(sceKernelAllocateDirectMemory(0, 5056ll << 20, 4ull << 30, 0, 0, &other) == ERROR(35));
    CHECK(!sceKernelReleaseDirectMemory(place, 1ull << 30));

    void *flexible = 0;
    CHECK(!sceKernelMapFlexibleMemory(&flexible, 5 << 20, 3, 0));
    for (int i = 0; i < 5 << 20; i += 1 << 16) { CHECK(!((char *)flexible)[i]); ((char *)flexible)[i] = 1; }
    CHECK(!sceKernelMunmap(flexible, 5 << 20));
    a = mmap(0, 100, 3, 0x1002, -1, 0);
    CHECK(a != (void *)-1 && !a[0]);
    a[0] = 1;
    CHECK(!msync(a, 100, 0) && !munmap(a, 100));
    CHECK(mmap(0, 100, 3, 2, 5, 0) == (void *)-1 && *__error() == 19);
    return 0;
}

static void *add(void *argument) {
    mine += (uintptr_t)argument;
    module_thread += mine;
    *__error() = (int)(uintptr_t)argument;
    for (int i = 0; i < TURNS; ++i) {
        if (scePthreadMutexLock(&mutex)) return 0;
        ++total;
        if (scePthreadMutexUnlock(&mutex)) return 0;
    }
    return (void *)(module_thread * 1000 + (uint64_t)*__error());
}
static void deep(int levels, void *result) {
    volatile char here[100];
    here[levels % 100] = 1;
    if (levels) deep(levels - 1, result);
    else scePthreadExit(result);
    here[0] = 2;
}
static void *leave(void *argument) { deep(500, argument); return 0; }

static int threads(void) {
    Handle made[THREADS], attributes, alone;
    void *result;
    int priority = 800;
    uint64_t mask = 0;
    CHECK(mine == 7 && module_thread == 40 && module_started == 1);
    CHECK(!scePthreadMutexInit(&mutex, 0, "soma"));
    CHECK(!scePthreadAttrInit(&attributes));
    CHECK(scePthreadAttrSetstacksize(&attributes, 100) == ERROR(22));
    CHECK(!scePthreadAttrSetstacksize(&attributes, 256 << 10) && !scePthreadAttrSetschedparam(&attributes, &priority));
    CHECK(!scePthreadAttrSetaffinity(&attributes, 0x3e));
    for (uintptr_t i = 0; i < THREADS; ++i) CHECK(!scePthreadCreate(&made[i], &attributes, add, (void *)i, "soma"));
    CHECK(!scePthreadGetprio(made[0], &priority) && priority == 800);
    CHECK(!scePthreadAttrDestroy(&attributes) && scePthreadAttrDestroy(&attributes) == ERROR(22));
    for (uintptr_t i = 0; i < THREADS; ++i) {
        CHECK(!scePthreadJoin(made[i], &result));
        CHECK((uintptr_t)result == (40 + 7 + i) * 1000 + i);
    }
    CHECK(total == THREADS * TURNS && mine == 7 && module_thread == 40);
    CHECK(scePthreadJoin(made[0], 0) == ERROR(22) && scePthreadJoin(scePthreadSelf(), 0));
    CHECK(!scePthreadMutexDestroy(&mutex));

    CHECK(!scePthreadAttrInit(&attributes) && !scePthreadAttrGet(scePthreadSelf(), &attributes));
    CHECK(!scePthreadAttrGetaffinity(&attributes, &mask) && mask == 0x7f && !scePthreadAttrDestroy(&attributes));
    CHECK(!scePthreadCreate(&alone, 0, leave, (void *)1234, 0) && !scePthreadEqual(alone, scePthreadSelf()));
    CHECK(!scePthreadJoin(alone, &result) && result == (void *)1234);
    return 0;
}

static void *holds(void *argument) {
    (void)argument;
    return (void *)(intptr_t)(scePthreadMutexTrylock(&mutex) == ERROR(16) && scePthreadMutexUnlock(&mutex) == ERROR(1));
}
static void *answer(void *argument) {
    (void)argument;
    scePthreadMutexLock(&mutex);
    for (int i = 0; i < 200; ++i) {
        while (order % 2 == 0) scePthreadCondWait(&condition, &mutex);
        ++order;
        scePthreadCondSignal(&condition);
    }
    scePthreadMutexUnlock(&mutex);
    return 0;
}
static int locks(void) {
    Handle attributes, other, lock = 0;
    void *result;
    mutex = 0; /* one that no one prepared: the first use does it */
    CHECK(!scePthreadMutexLock(&mutex) && scePthreadMutexLock(&mutex) == ERROR(11));
    CHECK(!scePthreadCreate(&other, 0, holds, 0, "outra") && !scePthreadJoin(other, &result) && result);
    CHECK(!scePthreadMutexUnlock(&mutex) && scePthreadMutexUnlock(&mutex) == ERROR(1) && !scePthreadMutexDestroy(&mutex));
    CHECK(!scePthreadMutexattrInit(&attributes) && !scePthreadMutexattrSettype(&attributes, 2));
    CHECK(!scePthreadMutexInit(&mutex, &attributes, "muitas vezes"));
    for (int i = 0; i < 3; ++i) CHECK(!scePthreadMutexLock(&mutex));
    for (int i = 0; i < 2; ++i) CHECK(!scePthreadMutexUnlock(&mutex));
    CHECK(!scePthreadCreate(&other, 0, holds, 0, "outra") && !scePthreadJoin(other, &result) && result);

    CHECK(!scePthreadCondInit(&condition, 0, "vez"));
    const uint64_t before = sceKernelGetProcessTime();
    CHECK(scePthreadCondTimedwait(&condition, &mutex, 30000) == ERROR(60));
    CHECK(sceKernelGetProcessTime() - before >= 25000);
    CHECK(!scePthreadCreate(&other, 0, answer, 0, "resposta"));
    for (int i = 0; i < 200; ++i) {
        ++order;
        CHECK(!scePthreadCondBroadcast(&condition));
        while (order % 2) CHECK(!scePthreadCondWait(&condition, &mutex));
    }
    CHECK(order == 400 && !scePthreadMutexUnlock(&mutex) && !scePthreadJoin(other, 0) && !scePthreadCondDestroy(&condition));

    CHECK(!scePthreadRwlockInit(&lock, 0, "leitura") && !scePthreadRwlockRdlock(&lock) && !scePthreadRwlockRdlock(&lock));
    CHECK(scePthreadRwlockTrywrlock(&lock) == ERROR(16));
    CHECK(!scePthreadRwlockUnlock(&lock) && !scePthreadRwlockUnlock(&lock) && !scePthreadRwlockWrlock(&lock) && !scePthreadRwlockUnlock(&lock));
    return 0;
}

static int once, times;
static uint32_t key;
static uint64_t erased;
static void first(void) { sceKernelUsleep(5000); ++times; }
static void erase(void *value) {
    __atomic_fetch_add(&erased, (uintptr_t)value, __ATOMIC_SEQ_CST);
    if (value == (void *)100) scePthreadSetspecific(key, (void *)1000); /* it is called again */
}
static void *keeps(void *argument) {
    scePthreadOnce(&once, first);
    if (times != 1 || scePthreadGetspecific(key)) return 0;
    scePthreadSetspecific(key, argument);
    return scePthreadGetspecific(key);
}
static Handle flag;
static void *signals(void *argument) {
    (void)argument;
    scePthreadDetach(scePthreadSelf());
    sceKernelUsleep(5000);
    sceKernelSetEventFlag(flag, 6);
    return 0;
}
static int ended;
static void *alone(void *argument) {
    scePthreadDetach(scePthreadSelf());
    __atomic_fetch_add(&ended, 1, __ATOMIC_SEQ_CST);
    return argument;
}
static int callbacks(void) { /* the system calls functions of the program */
    Handle made[4];
    void *result;
    CHECK(!scePthreadKeyCreate(&key, erase) && !scePthreadSetspecific(key, (void *)3));
    for (uintptr_t i = 0; i < 4; ++i) CHECK(!scePthreadCreate(&made[i], 0, keeps, (void *)(i == 3 ? 100 : i + 1), "chave"));
    for (uintptr_t i = 0; i < 4; ++i) CHECK(!scePthreadJoin(made[i], &result) && result == (void *)(i == 3 ? 100 : i + 1));
    CHECK(erased == 1 + 2 + 3 + 100 + 1000 && times == 1 && scePthreadGetspecific(key) == (void *)3);
    CHECK(!scePthreadKeyDelete(key) && scePthreadKeyDelete(key) == ERROR(22));

    uint64_t bits = 0;
    uint32_t time = 10000;
    CHECK(!sceKernelCreateEventFlag(&flag, "aviso", 0x22, 0, 0));
    CHECK(sceKernelWaitEventFlag(flag, 4, 1, &bits, &time) == ERROR(60));
    CHECK(!scePthreadCreate(&made[0], 0, signals, 0, "aviso"));
    CHECK(!sceKernelWaitEventFlag(flag, 4, 1, &bits, 0) && bits == 6 && !sceKernelDeleteEventFlag(flag));
    for (int i = 1; i <= 300; ++i) { /* more than the memory and the system would allow, if these stayed */
        CHECK(!scePthreadCreate(&made[0], 0, alone, 0, "sozinha"));
        while (i % 10 == 0 && __atomic_load_n(&ended, __ATOMIC_SEQ_CST) < i) sceKernelUsleep(100);
    }
    return 0;
}

static int files(void) {
    static char buffer[3 << 20];
    _Alignas(8) uint8_t about[120];
    int64_t size;
    int file = sceKernelOpen("/app0/dados.bin", 0, 0);
    CHECK(file > 2 && !sceKernelFstat(file, about));
    size = *(int64_t *)&about[72];
    CHECK(size == sizeof buffer && (about[9] & 0xf0) == 0x80); /* a file */
    CHECK(sceKernelRead(file, buffer, sizeof buffer) == size && !sceKernelRead(file, buffer, 1));
    for (uint32_t i = 0; i < sizeof buffer; i += 977) CHECK((uint8_t)buffer[i] == (uint8_t)(i * 7 + (i >> 8)));
    CHECK(sceKernelLseek(file, 10, 0) == 10 && sceKernelPread(file, buffer, 3, 1000) == 3 && (uint8_t)buffer[0] == (uint8_t)(7000 + 3));
    CHECK(sceKernelRead(file, buffer, 1) == 1 && buffer[0] == 70 && !sceKernelClose(file) && sceKernelClose(file) == ERROR(9));
    CHECK(sceKernelOpen("/app0/nada", 0, 0) == ERROR(2) && sceKernelOpen("/app0/novo", 0x201, 0777) == ERROR(30));

    file = sceKernelOpen("/app0", 0x20000, 0); /* a folder */
    int64_t base;
    int found = 0, length;
    CHECK(file > 2 && !sceKernelFstat(file, about) && (about[9] & 0xf0) == 0x40);
    while ((length = sceKernelGetdirentries(file, buffer, 1024, &base)) > 0)
        for (int at = 0; at < length; at += *(uint16_t *)&buffer[at + 4])
            found += (same(&buffer[at + 8], "dados.bin") && buffer[at + 6] == 8) || (same(&buffer[at + 8], "pasta") && buffer[at + 6] == 4);
    CHECK(!length && found == 2 && !sceKernelClose(file));

    sceKernelUnlink("/data/pasta/b.txt");
    sceKernelRmdir("/data/pasta");
    CHECK(!sceKernelMkdir("/data/pasta", 0777) && sceKernelMkdir("/data/pasta", 0777) == ERROR(17));
    file = sceKernelOpen("/data/pasta/a.txt", 0x602, 0777);
    CHECK(file > 2 && sceKernelWrite(file, "abcdefgh", 8) == 8 && sceKernelPwrite(file, "XY", 2, 3) == 2);
    CHECK(sceKernelWrite(file, "i", 1) == 1 && !sceKernelFtruncate(file, 7) && sceKernelLseek(file, 0, 0) == 0);
    CHECK(sceKernelRead(file, buffer, 100) == 7);
    buffer[7] = 0;
    CHECK(same(buffer, "abcXYfg") && !sceKernelClose(file));
    CHECK(!sceKernelRename("/data/pasta/a.txt", "/data/pasta/b.txt") && sceKernelStat("/data/pasta/a.txt", about) == ERROR(2));
    CHECK(!sceKernelStat("/data/pasta/b.txt", about) && *(int64_t *)&about[72] == 7);
    CHECK(!sceKernelUnlink("/data/pasta/b.txt") && !sceKernelRmdir("/data/pasta"));
    return 0;
}

static int clocks(void) {
    const uint64_t ticks = sceKernelReadTsc(), time = sceKernelGetProcessTime();
    sceKernelUsleep(50000);
    const uint64_t passed = sceKernelGetProcessTime() - time, counted = (sceKernelReadTsc() - ticks) * 1000000 / sceKernelGetTscFrequency();
    CHECK(passed >= 45000 && passed < 1000000 && counted + counted / 20 > passed && passed + passed / 20 + 2000 > counted);
    static const int clock_numbers[] = {0, 4, 13, 14, 15};
    Time now;
    for (unsigned i = 0; i < COUNT(clock_numbers); ++i) CHECK(!clock_gettime(clock_numbers[i], &now) && (uint64_t)now.nanoseconds < 1000000000);
    CHECK(clock_gettime(99, &now) == -1 && *__error() == 22);
    int64_t of_day[2], usage[18];
    int32_t zone[2];
    CHECK(!gettimeofday(of_day, 0) && of_day[0] > 1700000000 && !getrusage(0, usage));
    CHECK(!sceKernelGettimezone(zone) && zone[0] > -900 && zone[0] < 900);
    uint64_t random[2] = {0, 0}, size = sizeof random;
    CHECK(!sysctl((const int[]){1, 37}, 2, random, &size, 0, 0) && random[0] != random[1]);
    return 0;
}

PUBLIC int game_entry(const struct { uint64_t count; const char *arguments[1]; } *parameters, void (*at_exit)(void)) {
    CHECK(parameters->count == 1 && same(parameters->arguments[0], "/app0/eboot.bin") && same(__progname, "eboot.bin"));
    CHECK(__stack_chk_guard && sceKernelGetProcParam() == guest_parameters);
    char mode = 0; /* what the test wants */
    const int file = sceKernelOpen("/app0/modo.txt", 0, 0);
    if (file > 2) { sceKernelRead(file, &mode, 1); sceKernelClose(file); }
    if (mode == 'a') scePadSetLightBar(1, 0);
    if (mode == 'q') *(volatile int *)(uintptr_t)0x1230 = 1;
    if (mode == 'g') bad_command();
    if (mode == 's') _exit(7);
    if (mode == 'l') for (;;) sceKernelReadTsc(); /* the report has to end while a thread goes on calling */
    if (mode == 'w') { scePthreadMutexInit(&mutex, 0, "espera"); scePthreadCondInit(&condition, 0, "nunca"); scePthreadMutexLock(&mutex); scePthreadCondWait(&condition, &mutex); }
    if (mode == 'f') at_exit();
    static int (*const parts[])(void) = {memory, threads, locks, callbacks, files, clocks, devices};
    for (unsigned i = 0; i < COUNT(parts); ++i) {
        const int line = parts[i]();
        if (line) return line;
    }
    return 0;
}
