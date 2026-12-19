/* SPDX-License-Identifier: GPL-2.0-or-later
 * Memory on demand over the console's kernel. The bookkeeping alone is in tests/test_demand.c. */
#include "../tests/check.h"
#include "demand.h"
#include <pthread.h>
#include <string.h>
#include <switch.h>

#define C DEMAND_CHUNK
enum { SHARED = 64, THREADS = 4 };
void test_note(const char *format, ...) __attribute__((format(printf, 1, 2)));

static char *shared;
static int waiting;

/* All threads reach the same untouched chunks at the same time */
static void *add_one(void *argument) {
    (void)argument;
    __atomic_fetch_add(&waiting, 1, __ATOMIC_SEQ_CST);
    while (__atomic_load_n(&waiting, __ATOMIC_SEQ_CST) < THREADS) svcSleepThread(0);
    for (int i = 0; i < SHARED; ++i) __atomic_fetch_add((int *)(shared + (size_t)i * C + 64), 1, __ATOMIC_SEQ_CST);
    return NULL;
}

/* Every vector register and the flags, with a fault in the middle */
static void check_registers(void *untouched) {
    static _Alignas(16) unsigned char before[512], after[512];
    for (int i = 0; i < 512; ++i) before[i] = (unsigned char)(i * 7 + 1);
    u64 carry;
#define PAIRS(op, at) \
    op " q0, q1, [" at "]\n" op " q2, q3, [" at ", #32]\n" op " q4, q5, [" at ", #64]\n" op " q6, q7, [" at ", #96]\n" \
    op " q8, q9, [" at ", #128]\n" op " q10, q11, [" at ", #160]\n" op " q12, q13, [" at ", #192]\n" \
    op " q14, q15, [" at ", #224]\n" op " q16, q17, [" at ", #256]\n" op " q18, q19, [" at ", #288]\n" \
    op " q20, q21, [" at ", #320]\n" op " q22, q23, [" at ", #352]\n" op " q24, q25, [" at ", #384]\n" \
    op " q26, q27, [" at ", #416]\n" op " q28, q29, [" at ", #448]\n" op " q30, q31, [" at ", #480]\n"
    __asm__ volatile(PAIRS("ldp", "%1") "cmp %3, %3\n" "str %3, [%3]\n" "cset %0, eq\n" PAIRS("stp", "%2")
                     : "=&r"(carry) : "r"(before), "r"(after), "r"(untouched)
                     : "memory", "cc", "v0", "v1", "v2", "v3", "v4", "v5", "v6", "v7", "v8", "v9", "v10", "v11", "v12",
                       "v13", "v14", "v15", "v16", "v17", "v18", "v19", "v20", "v21", "v22", "v23", "v24", "v25", "v26",
                       "v27", "v28", "v29", "v30", "v31");
    CHECK_EQ(memcmp(before, after, sizeof before), 0);
    CHECK_EQ(carry, 1);
    CHECK_EQ(*(u64 *)untouched, (u64)untouched);
}

int test_demand(void) {
    u64 total = 0;
    svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
    /* More than the console has; less when the loader gave 36-bit addresses */
    const size_t size = (size_t)6 << 30, large = total > (u64)3000 << 20 ? (size_t)2 << 30 : (size_t)128 << 20;
    char *memory = demand_reserve(size);
    CHECK(memory != NULL); CHECK_EQ(demand_stats().committed, 0);

    /* through a call first: if the kernel refuses, this says so; a fault would close the program */
    CHECK(demand_commit(memory, 1)); CHECK_EQ(*(volatile int *)memory, 0); *(volatile int *)memory = 7;
    CHECK_EQ(*(volatile int *)memory, 7);

    volatile u64 *last = (volatile u64 *)(memory + size - 8);
    CHECK_EQ(*last, 0); *last = 9; CHECK_EQ(*last, 9);
    CHECK_EQ(demand_stats().committed, 2 * C); CHECK_EQ(demand_stats().faults, 1);
    check_registers(memory + 5 * C);

    pthread_t threads[THREADS];
    shared = memory + 100 * C; waiting = 0;
    for (int i = 0; i < THREADS; ++i) CHECK_EQ(pthread_create(&threads[i], NULL, add_one, NULL), 0);
    for (int i = 0; i < THREADS; ++i) pthread_join(threads[i], NULL);
    for (int i = 0; i < SHARED; ++i) CHECK_EQ(*(int *)(shared + (size_t)i * C + 64), THREADS);
    CHECK_EQ(demand_stats().committed, (3 + SHARED) * C);

    /* the system's services reading and writing it */
    static const char path[] = "sdmc:/switch/victory-nx/teste.bin";
    char *out = memory + 200 * C - 5000, *in = memory + 210 * C - 5000;
    CHECK(demand_commit(out, 10000)); CHECK(demand_commit(in, 10000));
    for (int i = 0; i < 10000; ++i) out[i] = (char)(i * 31);
    FILE *file = fopen(path, "wb"); CHECK(file != NULL); setvbuf(file, NULL, _IONBF, 0);
    size_t written = fwrite(out, 1, 10000, file); fclose(file);
    file = fopen(path, "rb"); CHECK(file != NULL); setvbuf(file, NULL, _IONBF, 0);
    size_t got = fread(in, 1, 10000, file); fclose(file); remove(path);
    CHECK_EQ(written, 10000); CHECK_EQ(got, 10000); CHECK_EQ(memcmp(in, out, 10000), 0);

    /* the cost of a fault, then a large amount at once */
    char *timed = memory + 300 * C, *many = memory + 1000 * C;
    u64 start = armGetSystemTick();
    for (int i = 0; i < 64; ++i) timed[(size_t)i * C] = 1;
    u64 each = armTicksToNs(armGetSystemTick() - start) / 64 / 1000;
    size_t given = 0;
    while (given < large && demand_commit(many + given, C)) given += C;
    CHECK_EQ(given >> 20, large >> 20);
    for (size_t at = 0; at < large; at += 4096) *(u64 *)(many + at) = (u64)at + 1;
    for (size_t at = 0; at < large; at += 4096) CHECK_EQ(*(u64 *)(many + at), at + 1);

    /* all of it goes back to the heap, and is zero when it returns */
    CHECK(demand_release(memory, size)); CHECK_EQ(demand_stats().committed, 0);
    void *heap = malloc(large / 2); CHECK(heap != NULL); free(heap);
    CHECK_EQ(*(volatile int *)memory, 0); CHECK_EQ(*(u64 *)many, 0);
    CHECK(demand_release(memory, size));
    test_note("%zu MiB reservados, %zu usados e devolvidos, %llu us por falta", size >> 20, large >> 20, (unsigned long long)each);
    return 0;
}
