/* SPDX-License-Identifier: GPL-2.0-or-later
 * A program and a module in the PS4's format, translated and linked to functions written here, give the same answers as
 * the same sources built for this processor. */
#define HOST_SIDE
#include "ps4_guest.h"
#include "ps4_names.h"
#include "../check.h"
#include <setjmp.h>
#include <stdarg.h>
#include <stdlib.h>
#ifdef __SWITCH__
void test_note(const char *format, ...) __attribute__((format(printf, 1, 2)));
extern void (*volatile test_on_crash)(const char *what); /* switch/main.c */
extern jmp_buf trapped; /* test_recomp.c, with x64_trap */
extern const char *volatile trap_message;
#else
#define test_note(...) (printf("formato do PS4: " __VA_ARGS__), printf("\n"))
static void (*volatile test_on_crash)(const char *what);
static jmp_buf trapped;
static const char *volatile trap_message;
void x64_trap(X64Ctx *ctx, uint64_t address, const char *what) {
    (void)ctx; (void)address;
    trap_message = what;
    longjmp(trapped, 1);
}
#endif

extern const X64Image ps4_image;
static const uint8_t image_bytes[] = {
#embed "ps4/image.bin"
};

/* The system */
static X64Ctx *running; /* NULL while the native copy runs */
static uint64_t native_values[4] = {10, 20, 30, 40}, translated_values[4] = {10, 20, 30, 40};
extern uint64_t host_values[4] __attribute__((alias("native_values")));
uint64_t HOST host_add8(uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t e, uint64_t f, uint64_t g, uint64_t h) {
    return a + 3 * b + 5 * c + 7 * d + 11 * e + 13 * f + 17 * g + 19 * h;
}
double HOST host_mix(int a, double b, float c, int64_t d, double e, uint8_t f) { return a + b * 2 + (double)c * 3 + (double)d * 5 + e * 7 + f * 11; }
float HOST host_half(float value) { return value / 2; }
void HOST host_sort(uint64_t *values, uint64_t count, int HOST (*compare)(const uint64_t *, const uint64_t *)) {
    for (uint64_t i = 1; i < count; ++i)
        for (uint64_t k = i; k; --k) {
            const uint64_t pair[] = {(uint64_t)(uintptr_t)&values[k - 1], (uint64_t)(uintptr_t)&values[k]}, kept = values[k];
            if ((running ? (int)x64_call(running, (uint64_t)(uintptr_t)compare, 2, pair) : compare(&values[k - 1], &values[k])) <= 0) break;
            values[k] = values[k - 1];
            values[k - 1] = kept;
        }
}
#ifdef __aarch64__
int host_format(char *text, uint64_t size, const char *format, ...) {
    va_list list;
    va_start(list, format);
    const int length = vsnprintf(text, size, format, list);
    va_end(list);
    return length;
}
#else /* clang does not write variadic functions of another system: the registers are the same with the ones in use here */
int HOST host_format(char *text, uint64_t size, const char *format, long long a, long long b, long long unused, double c, double d) {
    (void)unused;
    return snprintf(text, size, format, a, c, b, d);
}
#endif
uint64_t HOST host_absent(void) { return 0; } /* for the native copy, which does not call it */
static uint64_t HOST replacement(uint64_t value) { return value * 2; }

static int replace;
static int find(const char *name, X64Native *native) {
    static const struct { const char *name; void (*function)(void); } functions[] = {
        {NID_host_add8, (void (*)(void))host_add8}, {NID_host_mix, (void (*)(void))host_mix}, {NID_host_half, (void (*)(void))host_half},
        {NID_host_sort, (void (*)(void))host_sort}, {NID_host_format, (void (*)(void))host_format}};
    for (size_t i = 0; i < sizeof functions / sizeof *functions; ++i)
        if (!strcmp(name, functions[i].name)) { native->function = functions[i].function; return 1; }
    if (!strcmp(name, NID___tls_get_addr)) { native->translated = x64_tls_get_addr; return 1; }
    if (!strcmp(name, NID_host_values)) { native->object = translated_values; return 1; }
    if (!strcmp(name, NID_module_replaced) && replace) { native->function = (void (*)(void))replacement; return 1; }
    return 0;
}

static const char *absent;
static void missing(const X64Import *import) { absent = import->name; }

static void crashed(const char *what) {
    trap_message = what;
    longjmp(trapped, 1);
}

static uint8_t *memory;
static uint64_t call(X64Ctx *ctx, uint64_t rva, uint64_t first, uint64_t second) {
    static uint64_t result;
    result = 0;
    trap_message = NULL;
    const X64Ctx before = *ctx;
    running = ctx;
    x64_enter(ctx);
    test_on_crash = crashed;
    if (setjmp(trapped) == 0) result = x64_call(ctx, (uint64_t)(uintptr_t)memory + rva, 2, (const uint64_t[]){first, second});
    x64_leave(ctx);
    test_on_crash = NULL;
    running = NULL;
    if (trap_message) ctx->rsp = before.rsp;
    else if (ctx->rsp != before.rsp || ctx->rbx != before.rbx || ctx->rbp != before.rbp || ctx->r12 != before.r12 ||
             ctx->r13 != before.r13 || ctx->r14 != before.r14 || ctx->r15 != before.r15) trap_message = "registradores trocados";
    return result;
}

static void *aligned(size_t align, size_t size) { /* never given back: the test runs once */
    uint8_t *p = calloc(1, size + align);
    return p ? p + (align - (uintptr_t)p % align) % align : NULL;
}

enum { CHECKS = 7, THREAD = 4, REPLACED = 6, ROUNDS = 5, STACK = 1 << 16 };
int main(void) {
    static const char *const names[CHECKS] = {"argumentos", "texto", "chamadas de volta", "outro módulo", "variáveis de thread",
                                              "ponteiros", "função trocada"};
    static _Alignas(16) uint8_t stacks[2][STACK];
    static X64Ctx threads[2];
    int bad = 0;
    const char *first = "";
    CHECK_EQ(sizeof image_bytes, ps4_image.size);
    memory = aligned(4096, ps4_image.size);
    CHECK(memory);
    CHECK_EQ(x64_image_load(&ps4_image, memory, image_bytes, find, missing), 1);
    CHECK(!strcmp(absent, NID_host_absent));

    for (size_t i = 0; i < ps4_image.relocation_count; ++i)
        CHECK(X64_M64(memory + ps4_image.relocations[i].place) - (uint64_t)(uintptr_t)memory == ps4_image.relocations[i].value);

    /* Both start like the PS4 does: the modules first */
    CHECK_EQ(ps4_image.module_count, 2);
    CHECK(ps4_image.modules[0].start == ~0ull && ps4_image.modules[1].start != ~0ull);
    CHECK_EQ(X64_M64(memory + ps4_image.parameters), 16);
    CHECK(ps4_image.tls_align >= 64);
    for (int i = 0; i < 2; ++i) {
        uint8_t *tls = aligned(ps4_image.tls_align, ps4_image.tls_size + ps4_image.tls_align);
        CHECK(tls);
        memset(tls, 0xee, ps4_image.tls_size + X64_TLS_HEAD);
        x64_image_thread(&ps4_image, memory, &threads[i], tls, stacks[i] + STACK);
    }
    CHECK_EQ(module_start(3, &bad), call(&threads[0], ps4_image.modules[1].start, 3, (uint64_t)(uintptr_t)&bad));

    uint64_t of_thread[ROUNDS];
    for (int round = 0; round < ROUNDS; ++round) {
        for (int check = 0; check < CHECKS; ++check) {
            const uint64_t seed = (uint64_t)(round * CHECKS + check + 1) * 0x9e3779b97f4a7c15;
            const uint64_t want = guest_start((uint64_t)check, seed), got = call(&threads[0], ps4_image.entry, (uint64_t)check, seed);
            if (check == THREAD) of_thread[round] = want;
            if (got == want && !trap_message) continue;
            printf("%s, rodada %d: %016llx, esperado %016llx %s\n", names[check], round, (unsigned long long)got, (unsigned long long)want,
                   trap_message ? trap_message : "");
            if (!bad++) first = names[check];
        }
    }
    /* Another thread starts again, and does not change what the first one has */
    for (int round = 0; round < ROUNDS; ++round) CHECK_EQ(call(&threads[1], ps4_image.entry, THREAD, 0), of_thread[round]);
    CHECK_EQ(call(&threads[0], ps4_image.entry, THREAD, 0), guest_start(THREAD, 0));
    CHECK(X64_M64(threads[0].fs_base) == threads[0].fs_base);

    /* By name, as the system finds what a module has */
    const uint64_t add = x64_image_find(&ps4_image, NID_module_add);
    CHECK(add);
    CHECK_EQ(call(&threads[0], add, 5, 6), module_add(5, 6));
    CHECK_EQ(x64_image_find(&ps4_image, "nada#module"), 0);

    /* What no one has stops with its name; the thread goes on after it */
    call(&threads[0], ps4_image.entry, CHECK_ABSENT, 0);
    CHECK(trap_message && !strcmp(trap_message, NID_host_absent));
    CHECK_EQ(call(&threads[0], ps4_image.entry, REPLACED, 20), 21);

    /* A function of the module can be replaced by a native one */
    replace = 1;
    CHECK_EQ(x64_image_load(&ps4_image, memory, image_bytes, find, NULL), 1);
    CHECK_EQ(call(&threads[0], ps4_image.entry, REPLACED, 20), 40);
    replace = 0;
    if (bad) test_note("%d de %d respostas diferentes; 1ª: %s", bad, CHECKS * ROUNDS, first);
    else test_note("%d respostas certas, %d imports", CHECKS * ROUNDS, (int)ps4_image.import_count);
    return bad != 0;
}
