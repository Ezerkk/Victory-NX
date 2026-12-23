/* SPDX-License-Identifier: GPL-2.0-or-later
 * The barriers of the translation with two cores: a thread sends messages to another with ordinary stores and loads,
 * as x86 allows. With the barriers no message may come late; without them, on ARM, some should, which shows that the
 * test sees the problem. Then measures what the barriers cost, for the next steps. On the PC nothing comes late. */
#include "../check.h"
#include "runner.h"
#include <stdlib.h>
#ifdef __SWITCH__
#include <switch.h>
#define REPORT "sdmc:/switch/victory-nx/medidas.txt"
void test_note(const char *format, ...) __attribute__((format(printf, 1, 2)));
typedef Thread Worker;
#define WORK(name) static void name(void *argument)
static int start(Worker *t, void (*run)(void *), void *argument, int core) {
    if (R_FAILED(threadCreate(t, run, argument, NULL, 0x10000, 0x2c, core))) return 0;
    if (R_SUCCEEDED(threadStart(t))) return 1;
    threadClose(t);
    return 0;
}
static void finish(Worker *t) { threadWaitForExit(t); threadClose(t); }
static uint64_t now(void) { return armTicksToNs(armGetSystemTick()); }
#else
#include <pthread.h>
#include <time.h>
#define REPORT "out/recomp/medidas.txt"
#define test_note(...) (printf("ordem entre threads: " __VA_ARGS__), printf("\n"))
void x64_trap(X64Ctx *ctx, uint64_t address, const char *what) { /* on the Switch, the one of test_recomp.c */
    (void)ctx; (void)address;
    printf("ordem entre threads: parou: %s\n", what);
    exit(1);
}
typedef pthread_t Worker;
#define WORK(name) static void *name(void *argument)
static int start(Worker *t, void *(*run)(void *), void *argument, int core) { (void)core; return pthread_create(t, NULL, run, argument) == 0; }
static void finish(Worker *t) { pthread_join(*t, NULL); }
static uint64_t now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000 + (uint64_t)t.tv_nsec;
}
#endif
enum { MESSAGES = 1000000, PAIRS = 3, REPEAT = 20000000 };

static _Alignas(4096) uint8_t image[1 << 16];
static _Alignas(64) uint64_t mailbox[16 * 9];
static _Alignas(64) uint8_t stacks[2][STACK_SIZE], output[PROGRAM_OUTPUT];
typedef struct { const X64Function *functions; uint64_t rva, result; uint8_t *stack; int kept; } Job;

#ifdef __SWITCH__
#define DONE return
#else
#define DONE return NULL
#endif
WORK(work) {
    Job *job = argument;
    job->kept = recomp_call(image, job->functions, job->rva, job->stack, mailbox, MESSAGES, &job->result);
    DONE;
}

/* How many times the receiver saw old data */
static uint64_t late(const X64Function *functions, int data, int sender_core, int receiver_core) {
    memset(mailbox, 0, sizeof mailbox);
    Job send = {functions, data ? recomp_order_send_data : recomp_order_send, 0, stacks[0], 0};
    Job receive = {functions, data ? recomp_order_receive_data : recomp_order_receive, 0, stacks[1], 0};
    Worker sender, receiver;
    CHECK(start(&receiver, work, &receive, receiver_core));
    const int sending = start(&sender, work, &send, sender_core);
    if (!sending) __atomic_store_n(&mailbox[0], ~0ull, __ATOMIC_SEQ_CST); /* the receiver can end */
    else finish(&sender);
    finish(&receiver);
    CHECK(sending);
    CHECK(send.kept && receive.kept);
    return receive.result;
}

static uint64_t time_programs(const X64Function *functions, uint64_t rva) {
    static const int times = 40;
    const uint64_t begin = now();
    uint64_t result;
    for (int i = 0; i < times; ++i) {
        recomp_load(image);
        CHECK(recomp_call(image, functions, rva, stacks[0], output, recomp_seed(i & 7), &result));
    }
    return (now() - begin) / (uint64_t)times;
}

#ifdef __aarch64__
/* Nanoseconds of each way of keeping the order, with data already in the cache */
static double cost(int way) {
    static _Alignas(64) uint64_t place[8];
    uint64_t value = 0, zero = 0;
    const uint64_t begin = now();
#define TIMES(code) for (int i = 0; i < REPEAT / 4; ++i) __asm__ volatile(code code code code : "+r"(value), "+r"(zero) : "r"(place) : "memory", "v0")
    switch (way) {
    case 0: TIMES("ldr %0, [%2]\n"); break;
    case 1: TIMES("ldr %0, [%2]\n\tdmb ishld\n"); break;
    case 2: TIMES("ldar %0, [%2]\n"); break;
    case 3: TIMES("str %0, [%2]\n"); break;
    case 4: TIMES("dmb ishst\n\tstr %0, [%2]\n"); break;
    case 5: TIMES("dmb ish\n\tstr %0, [%2]\n"); break;
    case 6: TIMES("stlr %0, [%2]\n"); break;
    /* The address of the next load depends on this one, which ARM respects */
    case 7: TIMES("ldr %0, [%2, %1]\n\teor %1, %0, %0\n"); break;
    case 8: TIMES("ldr q0, [%2]\n\tdmb ishld\n"); break;
    default: TIMES("ldr q0, [%2, %1]\n\tfmov %1, d0\n\teor %1, %1, %1\n"); break;
    }
    return (double)(now() - begin) / REPEAT;
}
#endif

int main(void) {
    CHECK(recomp_image_size() <= sizeof image);
    recomp_load(image);
    FILE *file = fopen(REPORT, "w");
    static const int cores[PAIRS][2] = {{1, 2}, {2, 1}, {0, 2}};
    uint64_t with = 0, without = 0, time_with = 0, time_without = 0;
    for (int i = 0; i < 2 * PAIRS; ++i) {
        const int *const pair = cores[i / 2], data = i % 2;
        const uint64_t a = late(x64_functions, data, pair[0], pair[1]), b = late(x64_unordered_functions, data, pair[0], pair[1]);
        if (file) fprintf(file, "nucleos %d e %d, %s: atrasadas com barreiras %llu, sem barreiras %llu, de %d\n", pair[0], pair[1], data ? "vetores" : "inteiros",
                          (unsigned long long)a, (unsigned long long)b, MESSAGES);
        with += a;
        without += b;
    }
    for (int i = 0; i < program_count; ++i) {
        const uint64_t a = time_programs(x64_functions, programs[i].rva), b = time_programs(x64_unordered_functions, programs[i].rva);
        if (file) fprintf(file, "%s: %llu ns com barreiras, %llu ns sem\n", programs[i].name, (unsigned long long)a, (unsigned long long)b);
        time_with += a;
        time_without += b;
    }
#ifdef __aarch64__
    static const char *const ways[] = {"ldr", "ldr + dmb ishld", "ldar", "str", "dmb ishst + str", "dmb ish + str", "stlr",
                                       "ldr + dependencia", "ldr q + dmb ishld", "ldr q + dependencia"};
    for (int i = 0; i < (int)(sizeof ways / sizeof *ways); ++i) {
        const double ns = cost(i);
        if (file) fprintf(file, "%s: %.2f ns\n", ways[i], ns);
    }
#endif
    if (file) fclose(file);
    test_note("atrasadas: %llu com barreiras, %llu sem; tempo com barreiras: %llu%%", (unsigned long long)with, (unsigned long long)without,
              (unsigned long long)(time_with * 100 / (time_without ? time_without : 1)));
    return with != 0;
}
