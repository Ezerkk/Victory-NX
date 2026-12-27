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
typedef struct { const X64Function *functions; uint64_t rva, result; uint8_t *stack; } Job;

#ifdef __SWITCH__
#define DONE return
#else
#define DONE return NULL
#endif
WORK(work) {
    Job *job = argument;
    job->result = recomp_call(image, job->functions, job->rva, job->stack, mailbox, MESSAGES);
    DONE;
}

/* How many times the receiver saw old data */
static uint64_t late(const X64Function *functions, int data, int sender_core, int receiver_core) {
    memset(mailbox, 0, sizeof mailbox);
    Job send = {functions, data ? recomp_order_send_data : recomp_order_send, 0, stacks[0]};
    Job receive = {functions, data ? recomp_order_receive_data : recomp_order_receive, 0, stacks[1]};
    Worker sender, receiver;
    CHECK(start(&receiver, work, &receive, receiver_core));
    const int sending = start(&sender, work, &send, sender_core);
    if (!sending) __atomic_store_n(&mailbox[0], ~0ull, __ATOMIC_SEQ_CST); /* the receiver can end */
    else finish(&sender);
    finish(&receiver);
    CHECK(sending);
    return receive.result;
}

static uint64_t time_programs(const X64Function *functions, uint64_t rva) {
    static const int times = 40;
    const uint64_t begin = now();
    for (int i = 0; i < times; ++i) {
        recomp_load(image);
        recomp_call(image, functions, rva, stacks[0], output, recomp_seed(i & 7));
    }
    return (now() - begin) / (uint64_t)times;
}

#ifdef __aarch64__
/* Nanoseconds of each way of keeping the order, with data already in the cache */
static double cost(int way) {
    static _Alignas(64) uint64_t place[8];
    uint64_t value = 0, zero = 0;
    const uint64_t begin = now();
#define TIMES(code) for (int i = 0; i < REPEAT / 4; ++i) __asm__ volatile(code code code code : "+r"(value), "+r"(zero) : "r"(place) : "memory", "cc", "x9", "x10", "v0")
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
    case 9: TIMES("ldr q0, [%2, %1]\n\tfmov %1, d0\n\teor %1, %1, %1\n"); break;
    /* What recomp/soon.py says: of memory that is near, of address 0x48, and of what was just written, alone and with a barrier */
    case 10: TIMES("prfm pldl1keep, [%2]\n"); break;
    case 11: TIMES("prfm pldl1keep, [%1, 72]\n"); break;
    case 12: TIMES("str %0, [%2]\n\tprfm pldl1keep, [%2]\n"); break;
    case 13: TIMES("str %0, [%2]\n\tprfm pldl1keep, [%2]\n\tdmb ish\n"); break;
    case 14: TIMES("str %0, [%2]\n\tdmb ish\n"); break;
    /* Ways to do without some of the barriers between stores: one of 8 bytes in the place of two of 4, two of 8 that are seen at
     * once, and looking first if the address is of memory that needs none */
    case 15: TIMES("dmb ishst\n\tstr %w0, [%2]\n\tdmb ishst\n\tstr %w0, [%2, 4]\n"); break;
    case 16: TIMES("orr x9, %0, %1, lsl 32\n\ttst %2, 7\n\tb.ne 1f\n\tdmb ishst\n\tstr x9, [%2]\n1:\n"); break;
    case 17: TIMES("dmb ishst\n\tstr %0, [%2]\n\tdmb ishst\n\tstr %0, [%2, 8]\n"); break;
    case 18: TIMES("dmb ishst\n1:\tldxp x9, x10, [%2]\n\tstxp w9, %0, %0, [%2]\n\tcbnz w9, 1b\n"); break;
    default: TIMES("sub x9, %2, %1\n\tcmp x9, 4096\n\tb.lo 1f\n\tstr %0, [%2]\n1:\n"); break;
    }
    return (double)(now() - begin) / REPEAT;
}

/* Nanoseconds to go over an object of 8 lines, with everything in order: as it is, or saying first which lines it will need
 * (recomp/soon.py). far: each one is somewhere that is not in the cache */
static double object(uint8_t *memory, size_t size, int loads, int early, int far) {
    enum { OBJECT = 512, TIMES = 200000 };
    const size_t count = size / OBJECT;
    const uint64_t begin = now();
    for (size_t i = 0; i < TIMES; ++i) {
        uint8_t *const at = memory + (far ? i * 7919 % count : i % 8) * OBJECT;
        uint64_t value = i;
#define EACH(code) code(0) code(64) code(128) code(192) code(256) code(320) code(384) code(448)
#define SOON_LOAD(n) "prfm pldl1keep, [%1, " #n "]\n\t"
#define SOON_STORE(n) "prfm pstl1keep, [%1, " #n "]\n\t"
#define LOAD(n) "add x9, %1, " #n "\n\tldar %0, [x9]\n\t"
#define STORE(n) "dmb ishst\n\tstr %0, [%1, " #n "]\n\t"
        if (early && loads) __asm__ volatile(EACH(SOON_LOAD) : "+r"(value) : "r"(at) : "memory");
        if (early && !loads) __asm__ volatile(EACH(SOON_STORE) : "+r"(value) : "r"(at) : "memory");
        if (loads) __asm__ volatile(EACH(LOAD) : "+r"(value) : "r"(at) : "x9", "memory");
        else __asm__ volatile(EACH(STORE) : "+r"(value) : "r"(at) : "memory");
    }
    return (double)(now() - begin) / TIMES;
}
#endif

int main(void) {
    CHECK(recomp_image_size() <= sizeof image);
    recomp_load(image);
    FILE *file = fopen(REPORT, "w");
    static const int cores[PAIRS][2] = {{1, 2}, {2, 1}, {0, 2}};
    uint64_t with = 0, without = 0, time_with = 0, time_without = 0;
    char soon[80] = "";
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
                                       "ldr + dependencia", "ldr q + dmb ishld", "ldr q + dependencia", "aviso", "aviso do endereco 0x48",
                                       "str + aviso", "str + aviso + dmb ish", "str + dmb ish", "duas de 4 com barreiras", "duas de 4 em uma de 8",
                                       "duas de 8 com barreiras", "duas de 8 com stxp", "conferir o endereco + str"};
    for (int i = 0; i < (int)(sizeof ways / sizeof *ways); ++i) {
        const double ns = cost(i);
        if (file) fprintf(file, "%s: %.2f ns\n", ways[i], ns);
    }
    const size_t large = 32 << 20;
    uint8_t *const memory = aligned_alloc(4096, large);
    if (memory) {
        double ns[8];
        memset(memory, 1, large);
        for (int i = 0; i < 8; ++i) {
            ns[i] = object(memory, large, i >> 1 & 1, i & 1, i >> 2);
            if (file) fprintf(file, "objeto de 8 linhas %s, %s%s: %.0f ns\n", i >> 2 ? "fora do cache" : "no cache", i >> 1 & 1 ? "leituras" : "gravacoes",
                              i & 1 ? ", avisando antes" : "", ns[i]);
        }
        free(memory);
        snprintf(soon, sizeof soon, "; 8 linhas: gravar %.0f/%.0f ns, ler %.0f/%.0f", ns[4], ns[5], ns[6], ns[7]);
    }
#endif
    if (file) fclose(file);
    test_note("atrasadas: %llu com barreiras, %llu sem; tempo com barreiras: %llu%%%s", (unsigned long long)with, (unsigned long long)without,
              (unsigned long long)(time_with * 100 / (time_without ? time_without : 1)), soon);
    return with != 0;
}
