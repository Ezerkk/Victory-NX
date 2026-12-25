/* SPDX-License-Identifier: GPL-2.0-or-later
 * PC only: the programs of make_between.py on the real CPU and translated. The results that the convention gives and all
 * the memory that they write have to be the same. */
#include "x64image.h"
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#ifdef _WIN32
#include <windows.h>
static void *executable(size_t size) { return VirtualAlloc(NULL, size, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE); }
#else
#include <sys/mman.h>
static void *executable(size_t size) {
    void *p = mmap(NULL, size, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return p == MAP_FAILED ? NULL : p;
}
#endif
extern const X64Image between_image;

enum { SINKS = 16 + 64 * 8, STACK = 1 << 16, ROUNDS = 6 };
static const struct { uint32_t rva; int results; } entries[] = {
#include "between.inc"
};

/* rdi, rsi, rdx, rcx; xmm0, xmm1; in the end rax, rdx and xmm0. The rest is the host's, and a program gives it back or not */
typedef struct { uint64_t integers[4], vectors[2][2], code, stack, rax, rdx, xmm0[2], kept[6], host; } Run;
Run between_run;
void between_go(void);
__asm__(".text\n.globl between_go\nbetween_go:\n"
        "push %rbx\npush %rbp\npush %rsi\npush %rdi\npush %r12\npush %r13\npush %r14\npush %r15\n"
        "lea between_run(%rip), %rax\nmov %rsp, 160(%rax)\n"
        "mov (%rax), %rdi\nmov 8(%rax), %rsi\nmov 16(%rax), %rdx\nmov 24(%rax), %rcx\nmovups 32(%rax), %xmm0\nmovups 48(%rax), %xmm1\n"
        "mov $1, %ebx\nmov $2, %ebp\nmov $3, %r12d\nmov $4, %r13d\nmov $5, %r14d\nmov $6, %r15d\n"
        "mov 72(%rax), %rsp\ncall *64(%rax)\n"
        "lea between_run(%rip), %rcx\nmov %rax, 80(%rcx)\nmov %rdx, 88(%rcx)\nmovups %xmm0, 96(%rcx)\n"
        "mov %rbx, 112(%rcx)\nmov %rbp, 120(%rcx)\nmov %r12, 128(%rcx)\nmov %r13, 136(%rcx)\nmov %r14, 144(%rcx)\nmov %r15, 152(%rcx)\n"
        "mov 160(%rcx), %rsp\n"
        "pop %r15\npop %r14\npop %r13\npop %r12\npop %rdi\npop %rsi\npop %rbp\npop %rbx\nret\n");

_Static_assert(offsetof(Run, code) == 64 && offsetof(Run, xmm0) == 96 && offsetof(Run, host) == 160, "the assembly has these numbers");

static jmp_buf trapped;
static const char *trap_message;
void x64_trap(X64Ctx *ctx, uint64_t address, const char *what) {
    (void)ctx; (void)address;
    trap_message = what;
    longjmp(trapped, 1);
}

static uint64_t next(uint64_t *state) {
    *state ^= *state >> 12; *state ^= *state << 25; *state ^= *state >> 27;
    return *state * 0x2545f4914f6cdd1dull;
}

int main(int count, char **arguments) {
    static uint8_t stack[2][STACK];
    static uint64_t answer[SINKS / 8];
    static X64Ctx ctx;
    const X64Image *image = &between_image;
    FILE *bytes = count > 1 ? fopen(arguments[1], "rb") : NULL;
    uint8_t *file = malloc(image->size), *memory = executable(image->size);
    if (!bytes || !memory || fread(file, 1, image->size, bytes) != image->size) { printf("uso: test_between image.bin\n"); return 1; }
    fclose(bytes);
    int bad = 0;
    const int number = sizeof entries / sizeof *entries;
    for (int i = 0; i < number; ++i) for (int round = 0; round < ROUNDS; ++round) {
        uint64_t state = (uint64_t)(i * ROUNDS + round + 1) * 0x9e3779b97f4a7c15ull;
        for (int k = 0; k < 4; ++k) between_run.integers[k] = next(&state) >> (next(&state) & 63);
        for (int k = 0; k < 4; ++k) between_run.vectors[k / 2][k % 2] = next(&state);
        memcpy(memory, file, image->size);
        between_run.code = (uint64_t)(uintptr_t)memory + entries[i].rva;
        between_run.stack = ((uint64_t)(uintptr_t)stack[0] + STACK - 64) & ~15ull;
        between_go();
        for (int k = 0; k < 6; ++k) if (between_run.kept[k] != (uint64_t)k + 1) { printf("programa %d: a própria CPU não devolve o registrador %d\n", i, k); return 1; }
        memcpy(answer, memory, SINKS);
        memcpy(memory, file, image->size);
        x64_image_thread(image, memory, &ctx, stack[1] + 4096, stack[1] + STACK);
        for (int k = 0; k < 2; ++k) memcpy(&ctx.vec[k].half[0], between_run.vectors[k], 16);
#ifdef X64_WATCH
        ctx.truth.v0 = ctx.vec[0].half[0].v;
        ctx.truth.v1 = ctx.vec[1].half[0].v;
#endif
        if (setjmp(trapped)) { printf("programa %d (%#x): parou: %s\n", i, entries[i].rva, trap_message); ++bad; break; }
        const uint64_t rax = x64_call(&ctx, (uint64_t)(uintptr_t)memory + entries[i].rva, 4, between_run.integers);
        const char *what = entries[i].results & 1 && rax != between_run.rax ? "rax" : entries[i].results & 2 && ctx.rdx != between_run.rdx ? "rdx" :
            entries[i].results & 4 && memcmp(&ctx.vec[0].half[0], between_run.xmm0, 16) ? "xmm0" : memcmp(answer, memory, SINKS) ? "a memória" : NULL;
        if (what) { if (bad++ < 10) printf("programa %d (%#x), rodada %d: %s não é igual\n", i, entries[i].rva, round, what); break; }
    }
    printf("entre funções: %d de %d programas inventados iguais à CPU\n", number - bad, number);
    return bad != 0;
}
