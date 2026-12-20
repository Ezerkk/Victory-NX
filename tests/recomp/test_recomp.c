/* SPDX-License-Identifier: GPL-2.0-or-later
 * Runs the translated cases and programs and compares them with what the PC's CPU answered (expected.inc, written by
 * native.c). What differs is described in a file, so that it can be looked into without the console. */
#include "../check.h"
#include "runner.h"
#include "expected.inc"
#include <setjmp.h>
#ifdef __SWITCH__
#include <switch.h>
#include <sys/stat.h>
#define REPORT "sdmc:/switch/victory-nx/tradutor.txt"
void test_note(const char *format, ...) __attribute__((format(printf, 1, 2)));
extern void (*volatile test_on_crash)(const char *what); /* switch/main.c */
#else
#define REPORT "out/recomp/tradutor.txt"
static void (*volatile test_on_crash)(const char *what); /* here, the PC's own debugger is better */
#define test_note(...) (printf("tradutor: " __VA_ARGS__), printf("\n"))
#endif
enum { MOST_REPORTED = 40 };

jmp_buf trapped; /* on the Switch, test_ps4.c also uses them */
const char *volatile trap_message;
#ifdef __SWITCH__
#include "../../boot/boot.h"
void boot_trap(X64Ctx *ctx, uint64_t address, const char *what); /* boot.c's own x64_trap, with another name there */
#endif
void x64_trap(X64Ctx *ctx, uint64_t address, const char *what) {
#ifdef __SWITCH__
    if (ctx == guest_context()) boot_trap(ctx, address, what);
#endif
    (void)ctx; (void)address;
    trap_message = what;
    longjmp(trapped, 1);
}

static void crashed(const char *what) {
    trap_message = what;
    longjmp(trapped, 1);
}

static void report_case(FILE *file, const Case *test, int number, int round, const X64Ctx *ctx) {
    fprintf(file, "caso %d rodada %d: %s%s%s\n", number, round, test->name, trap_message ? ", parou: " : "", trap_message ? trap_message : "");
    for (int i = 0; i < 16; ++i)
        fprintf(file, "r%d %016llx%s", i, (unsigned long long)(ctx->gpr[i] - (i == 4 || (test->pointers_out >> i & 1) ?
                (uint64_t)(uintptr_t)recomp_memory : 0)), i % 4 == 3 ? "\n" : " ");
    fprintf(file, "flags %llx\n", (unsigned long long)(x64_get_rflags(ctx) & test->flags));
    for (int i = 0; i < 64; ++i)
        fprintf(file, "%016llx%s", (unsigned long long)ctx->vec[i / 4].u64[i % 4], i % 4 == 3 ? "\n" : " ");
    for (int i = 0; i < MEMORY_SIZE / 8; ++i)
        fprintf(file, "%016llx%s", (unsigned long long)X64_M64(recomp_memory + i * 8), i % 8 == 7 ? "\n" : " ");
}

static int case_differs(int number, int round, X64Ctx *ctx) {
    recomp_prepare(&cases[number], number, round, ctx);
    trap_message = NULL;
    test_on_crash = crashed;
    if (setjmp(trapped) == 0) {
        x64_enter(ctx);
        cases[number].run(ctx);
    }
    x64_leave(ctx);
    test_on_crash = NULL;
    return trap_message || recomp_hash(&cases[number], ctx) != expected_cases[number * ROUNDS + round];
}

static uint64_t run_program(uint8_t *image, int number, int round, X64Ctx *mode) {
    static _Alignas(64) uint8_t output[PROGRAM_OUTPUT];
    static uint64_t result;
    result = 0;
    trap_message = NULL;
    recomp_load(image);
    x64_enter(mode); /* only so that there is something to go back to when the program stops in the middle */
    test_on_crash = crashed;
    if (setjmp(trapped) == 0) result = recomp_run_program(image, number, round, output);
    x64_leave(mode);
    test_on_crash = NULL;
    return result;
}

int main(void) {
    static X64Ctx ctx;
    static _Alignas(4096) uint8_t image[1 << 16];
    CHECK_EQ(sizeof expected_cases / sizeof *expected_cases, case_count * ROUNDS);
    CHECK_EQ(sizeof expected_programs / sizeof *expected_programs, program_count * PROGRAM_ROUNDS);
    CHECK(recomp_image_size() <= sizeof image);
#ifdef __SWITCH__
    mkdir("sdmc:/switch", 0777);
    mkdir("sdmc:/switch/victory-nx", 0777);
    const u64 start = armGetSystemTick();
#endif
    remove(REPORT); /* what is there is from another run */
    FILE *file = NULL;
    int bad_cases = 0, bad_programs = 0;
    const char *first = NULL;
    for (int i = 0; i < case_count; ++i) {
        for (int round = 0; round < ROUNDS; ++round) {
            if (!case_differs(i, round, &ctx)) continue;
            if (!first) first = cases[i].name;
            if (!file) file = fopen(REPORT, "w");
            if (file && bad_cases < MOST_REPORTED) report_case(file, &cases[i], i, round, &ctx);
            else if (file) fprintf(file, "caso %d rodada %d: %s\n", i, round, cases[i].name);
            ++bad_cases;
            break;
        }
    }
    for (int i = 0; i < program_count; ++i) {
        for (int round = 0; round < PROGRAM_ROUNDS; ++round) {
            const uint64_t got = run_program(image, i, round, &ctx), want = expected_programs[i * PROGRAM_ROUNDS + round];
            if (got == want) continue;
            if (!first) first = programs[i].name;
            if (!file) file = fopen(REPORT, "w");
            if (file) fprintf(file, "programa %s rodada %d: %016llx, CPU %016llx %s\n", programs[i].name, round, (unsigned long long)got,
                              (unsigned long long)want, trap_message ? trap_message : "");
            ++bad_programs;
            break;
        }
    }
    if (file) fclose(file);
#ifdef __SWITCH__
    const unsigned ms = (unsigned)(armTicksToNs(armGetSystemTick() - start) / 1000000);
#else
    const unsigned ms = 0;
#endif
    if (bad_cases || bad_programs)
        test_note("%d de %d casos e %d de %d programas diferentes; 1º: %.40s", bad_cases, case_count, bad_programs, program_count, first);
    else
        test_note("%d casos e %d programas iguais à CPU do PC (%u ms)", case_count, program_count, ms);
    return bad_cases || bad_programs;
}
