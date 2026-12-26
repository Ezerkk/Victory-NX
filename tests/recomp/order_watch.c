/* SPDX-License-Identifier: GPL-2.0-or-later
 * PC only: checks the barriers of recomp/order.py without trusting it. The translated programs are compiled with
 * ThreadSanitizer's instrumentation, so the compiler itself reports each load and store, here instead of to its
 * library. Every two accesses to memory that other threads could see must have the right barrier between them. */
#include "runner.h"
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>

static _Alignas(64) uint8_t output[PROGRAM_OUTPUT];
static uint8_t *image;
static const void *waiting_load; /* a load with no barrier after it yet */
static const void *waiting_chain; /* a load that only the ones that take `chain` wait for */
static int takes; /* do the next accesses? */
static const void *waiting_data; /* the same, of data */
static const void *waiting_store; /* of either kind */
static int data; /* the next accesses are of data (2: only the loads): what is data is order.py's own decision too */
static long checked, in_chain;
static uint64_t soon[4096]; /* what X64_SOON said that will surely be used, and was not yet */
static int soon_count;
static long said;
static int bad, number;

void x64_trap(X64Ctx *ctx, uint64_t address, const char *what) {
    (void)ctx; (void)address;
    printf("ordem: %s parou: %s\n", programs[number].name, what);
    exit(1);
}

/* The output and what can be written in the image. Not the stack: whether it is private is order.py's own decision,
 * checked in test_order.py. The image is as loaded: its ELF headers are at the start. */
static int seen_by_others(const void *address) {
    const uint64_t a = (uint64_t)(uintptr_t)address, rva = a - (uint64_t)(uintptr_t)image;
    if (a - (uint64_t)(uintptr_t)output < PROGRAM_OUTPUT) return 1;
    if (rva >= recomp_image_size()) return 0;
    const uint8_t *header = image + X64_M64(image + 0x20);
    for (int i = 0; i < X64_M16(image + 0x38); ++i, header += 56)
        if (X64_M32(header) == 1 && rva - X64_M64(header + 16) < X64_M64(header + 40)) return X64_M32(header + 4) >> 1 & 1;
    return 0;
}

static void problem(const char *what, const void *first, const void *second) {
    if (bad++ < 10) printf("ordem: %s: %s sem barreira (%p, %p)\n", programs[number].name, what, first, second);
}

void x64_order_soon(uint64_t address, int sure) {
    ++said;
    if (sure && soon_count < (int)(sizeof soon / sizeof *soon)) soon[soon_count++] = address;
}

static void used(const void *address) {
    for (int i = soon_count; i-- > 0;)
        if (soon[i] == (uint64_t)(uintptr_t)address) soon[i] = soon[--soon_count];
}

static void load(const void *address) {
    used(address);
    if (!seen_by_others(address)) return;
    ++checked;
    if (waiting_load) problem("leitura depois de leitura", waiting_load, address);
    if (waiting_chain && !takes) problem("leitura fora da corrente", waiting_chain, address);
    if (data) waiting_data = waiting_data ? waiting_data : address;
    else waiting_load = address, waiting_chain = NULL; /* who waits for this one waits for that one too */
}

static void store(const void *address) {
    used(address);
    if (!seen_by_others(address)) return;
    ++checked;
    /* To the same address it is always in order: ADD [m], r */
    if (waiting_load && waiting_load != address) problem("gravacao depois de leitura", waiting_load, address);
    if (waiting_chain && waiting_chain != address && !takes) problem("gravacao fora da corrente", waiting_chain, address);
    if (data != 1 && waiting_data && waiting_data != address) problem("gravacao depois de leitura de dados", waiting_data, address);
    if (data != 1 && waiting_store) problem("gravacao depois de gravacao", waiting_store, address);
    waiting_store = address;
}

void x64_order_watch(int loads, int stores) {
    if (loads) waiting_load = waiting_chain = waiting_data = NULL;
    if (stores) waiting_store = NULL;
}
void x64_order_data(int on) { data = on; }
void x64_order_loaded(void) { waiting_load = NULL; takes = 0; }
void x64_order_chained(void) {
    in_chain += waiting_load != NULL;
    waiting_chain = waiting_load;
    waiting_load = NULL;
}
void x64_order_takes(int on) { takes = on; }

/* What the instrumented code calls */
void __tsan_init(void) {}
#define SIZED(n) \
    void __tsan_read##n(void *p) { load(p); } \
    void __tsan_write##n(void *p) { store(p); } \
    void __tsan_unaligned_read##n(void *p) { load(p); } \
    void __tsan_unaligned_write##n(void *p) { store(p); }
SIZED(1) SIZED(2) SIZED(4) SIZED(8) SIZED(16)
void *__tsan_memcpy(void *to, const void *from, size_t size) { load(from); store(to); return memcpy(to, from, size); }
void *__tsan_memmove(void *to, const void *from, size_t size) { load(from); store(to); return memmove(to, from, size); }
void *__tsan_memset(void *to, int value, size_t size) { store(to); return memset(to, value, size); }
/* Atomic ones: the store waits for the earlier ones by itself, the load does not */
static void atomic(const void *address) {
    used(address);
    if (seen_by_others(address) && waiting_load) problem("atomica depois de leitura", waiting_load, address);
    if (seen_by_others(address) && waiting_chain && !takes) problem("atomica fora da corrente", waiting_chain, address);
}
#define ATOMIC(bits, type) \
    type __tsan_atomic##bits##_exchange(volatile type *p, type v, int order) { (void)order; atomic((void *)p); return __atomic_exchange_n(p, v, 5); } \
    type __tsan_atomic##bits##_fetch_add(volatile type *p, type v, int order) { (void)order; atomic((void *)p); return __atomic_fetch_add(p, v, 5); } \
    type __tsan_atomic##bits##_fetch_sub(volatile type *p, type v, int order) { (void)order; atomic((void *)p); return __atomic_fetch_sub(p, v, 5); } \
    type __tsan_atomic##bits##_fetch_and(volatile type *p, type v, int order) { (void)order; atomic((void *)p); return __atomic_fetch_and(p, v, 5); } \
    type __tsan_atomic##bits##_fetch_or(volatile type *p, type v, int order) { (void)order; atomic((void *)p); return __atomic_fetch_or(p, v, 5); } \
    type __tsan_atomic##bits##_compare_exchange_val(volatile type *p, type old, type v, int order, int failed) { \
        (void)order; (void)failed; atomic((void *)p); __atomic_compare_exchange_n(p, &old, v, 0, 5, 5); return old; \
    }
ATOMIC(8, uint8_t) ATOMIC(16, uint16_t) ATOMIC(32, uint32_t) ATOMIC(64, uint64_t)
void __tsan_atomic_thread_fence(int order) { (void)order; waiting_load = waiting_chain = waiting_data = waiting_store = NULL; }

int main(void) {
    image = malloc(recomp_image_size() + 4096);
    if (!image) return 1;
    image = (uint8_t *)(((uintptr_t)image + 4095) & ~(uintptr_t)4095);
    int done = 0;
    for (number = 0; number < program_count; ++number) {
        /* REP MOVS and the like are one access for order.py, and many here */
        if (strcmp(programs[number].name, "string_instructions") == 0) continue;
        ++done;
        for (int round = 0; round < PROGRAM_ROUNDS; ++round) {
            recomp_load(image);
            waiting_load = waiting_chain = waiting_data = waiting_store = NULL;
            takes = soon_count = 0;
            recomp_run_program(image, number, round, output);
            if (soon_count && bad++ < 10) printf("ordem: %s: %d avisos de memoria que nao foi usada\n", programs[number].name, soon_count);
        }
    }
    printf("ordem: %ld acessos de %d programas, %ld leituras encadeadas, %ld avisos, %d erros\n", checked, done, in_chain, said, bad);
    return bad != 0 || checked == 0 || in_chain == 0 || said == 0;
}
