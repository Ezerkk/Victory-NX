/* SPDX-License-Identifier: GPL-2.0-or-later
 * PC only: runs every case and every program on the real CPU and, in the same process, its translation; shows what
 * differs and writes the CPU's answers (expected.inc), which the Switch compares with its own.
 * Running the bytes from a table of registers follows tools/x64recomp/tests/difftest.py of OlympusPort, by KaueSantosOFC. */
#include "runner.h"
#include <math.h>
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

/* What FNSAVE keeps: the registers are in the order of the stack */
typedef struct __attribute__((packed)) { uint32_t control, status, tags, other[4]; struct __attribute__((packed)) { uint64_t m; uint16_t e; } st[8]; } Fpu;
typedef struct { uint64_t gpr[16]; X64Vec vec[16]; uint64_t flags, code; uint32_t mxcsr; Fpu fpu; } Native;
Native native_state;
uint64_t native_host_rsp, native_host_xmm[20];
uint32_t native_host_mxcsr;
uint16_t native_host_control;
void native_run(void);
extern const char native_back[];
#define EACH_GPR(op) op(0, rax) op(8, rcx) op(16, rdx) op(24, rbx) op(40, rbp) op(48, rsi) op(56, rdi) op(64, r8) op(72, r9) \
    op(80, r10) op(88, r11) op(96, r12) op(104, r13) op(112, r14) op(120, r15)
#define EACH_YMM(op) op(0) op(1) op(2) op(3) op(4) op(5) op(6) op(7) op(8) op(9) op(10) op(11) op(12) op(13) op(14) op(15)
#define LOAD(at, name) "mov native_state+" #at "(%rip), %" #name "\n"
#define SAVE(at, name) "mov %" #name ", native_state+" #at "(%rip)\n"
#define LOAD_YMM(n) "vmovdqu native_state+128+32*" #n "(%rip), %ymm" #n "\n"
#define SAVE_YMM(n) "vmovdqu %ymm" #n ", native_state+128+32*" #n "(%rip)\n"
#define HOST_XMM(op) op(6, 0) op(7, 16) op(8, 32) op(9, 48) op(10, 64) op(11, 80) op(12, 96) op(13, 112) op(14, 128) op(15, 144)
#define KEEP_XMM(n, at) "movups %xmm" #n ", native_host_xmm+" #at "(%rip)\n"
#define GIVE_XMM(n, at) "movups native_host_xmm+" #at "(%rip), %xmm" #n "\n"
__asm__(".text\n.globl native_run\n.globl native_back\nnative_run:\n"
        "push %rbx\npush %rbp\npush %rsi\npush %rdi\npush %r12\npush %r13\npush %r14\npush %r15\n" HOST_XMM(KEEP_XMM)
        "stmxcsr native_host_mxcsr(%rip)\nldmxcsr native_state+656(%rip)\n" EACH_YMM(LOAD_YMM)
        "fnstcw native_host_control(%rip)\nfrstor native_state+660(%rip)\n"
        "push native_state+640(%rip)\npopfq\n"
        "mov %rsp, native_host_rsp(%rip)\n" EACH_GPR(LOAD) "mov native_state+32(%rip), %rsp\n"
        "jmp *native_state+648(%rip)\n"
        "native_back:\n" SAVE(32, rsp) "mov native_host_rsp(%rip), %rsp\n" EACH_GPR(SAVE)
        "pushfq\npop native_state+640(%rip)\ncld\n" EACH_YMM(SAVE_YMM) "vzeroupper\n"
        "fnsave native_state+660(%rip)\nfldcw native_host_control(%rip)\n"
        "ldmxcsr native_host_mxcsr(%rip)\n" HOST_XMM(GIVE_XMM)
        "pop %r15\npop %r14\npop %r13\npop %r12\npop %rdi\npop %rsi\npop %rbp\npop %rbx\nret\n");
_Static_assert(offsetof(Native, vec) == 128 && offsetof(Native, flags) == 640 && offsetof(Native, code) == 648 &&
               offsetof(Native, mxcsr) == 656 && offsetof(Native, fpu) == 660 && sizeof(Fpu) == 108, "the assembly has these numbers");

static jmp_buf trapped;
static const char *trap_message;
void x64_trap(X64Ctx *ctx, uint64_t address, const char *what) {
    (void)ctx; (void)address;
    trap_message = what;
    longjmp(trapped, 1);
}

static void show(const char *name, int round, const char *what, uint64_t cpu, uint64_t translated) {
    printf("%s, rodada %d: %s: CPU %016llx, traducao %016llx\n", name, round, what, (unsigned long long)cpu, (unsigned long long)translated);
}

/* RCP and RSQRT: each answer is at most 1.5 * 2^-12 away from the exact value */
static int close_enough(uint64_t a, uint64_t b) {
    for (int i = 0; i < 2; ++i, a >>= 32, b >>= 32) {
        float x, y; const uint32_t p = (uint32_t)a, q = (uint32_t)b;
        memcpy(&x, &p, 4); memcpy(&y, &q, 4);
        if (p != q && !(isnan(x) && isnan(y)) && !(fabsf(x - y) <= fabsf(y) * 3.7e-4f)) return 0;
    }
    return 1;
}

static void fpu_to_cpu(const X64Fpu *from, Fpu *to) {
    memset(to, 0, sizeof *to);
    to->control = from->control;
    to->status = from->status | (uint32_t)from->top << 11;
    for (int i = 0; i < 8; ++i) {
        const X64F80 v = from->st[(from->top + i) & 7];
        to->st[i].m = v.m; to->st[i].e = v.e;
        if (!(from->used >> i & 1)) to->tags |= 3u << (2 * i);
    }
}

static void fpu_from_cpu(const Fpu *from, X64Fpu *to) {
    to->control = (uint16_t)from->control;
    to->status = from->status & 0x477f;
    to->top = from->status >> 11 & 7;
    to->used = 0;
    for (int i = 0; i < 8; ++i) {
        to->st[(to->top + i) & 7] = (X64F80){from->st[i].m, from->st[i].e};
        if ((from->tags >> (2 * i) & 3) != 3) to->used |= (uint8_t)(1 << i);
    }
}

static int run_case(int number, uint8_t *code, FILE *expected) {
    static const char *const flag_names[] = {"CF", "", "PF", "", "", "", "ZF", "SF", "", "", "DF", "OF"};
    static uint8_t memory[MEMORY_SIZE];
    const Case *test = &cases[number];
    memcpy(code, test->code, test->size);
    memcpy(code + test->size, "\xff\x25\0\0\0\0", 6); /* jmp *(next 8 bytes) */
    X64_M64(code + test->size + 6) = (uint64_t)(uintptr_t)native_back;
    int bad = 0;
    if (getenv("MOSTRAR")) { printf("%d %s\n", number, test->name); fflush(stdout); } /* when one of them closes the program */
    for (int round = 0; round < ROUNDS; ++round) {
        static X64Ctx ctx, cpu;
        recomp_prepare(test, number, round, &ctx);
        memcpy(memory, recomp_memory, MEMORY_SIZE);
        memcpy(native_state.gpr, ctx.gpr, sizeof ctx.gpr);
        memcpy(native_state.vec, ctx.vec, sizeof ctx.vec);
        native_state.flags = x64_get_rflags(&ctx);
        native_state.mxcsr = ctx.mxcsr;
        if (!test->fpu) x64_fpu_reset(&ctx);
        fpu_to_cpu(&ctx.fpu, &native_state.fpu);
        native_state.code = (uint64_t)(uintptr_t)code;
        native_run();
        cpu = ctx;
        memcpy(cpu.gpr, native_state.gpr, sizeof cpu.gpr);
        memcpy(cpu.vec, native_state.vec, sizeof cpu.vec);
        x64_set_rflags(&cpu, native_state.flags);
        fpu_from_cpu(&native_state.fpu, &cpu.fpu);
        fprintf(expected, "%#x,", recomp_hash(test, &cpu));
        for (int i = 0; i < MEMORY_SIZE; ++i) { uint8_t v = recomp_memory[i]; recomp_memory[i] = memory[i]; memory[i] = v; }

        if (setjmp(trapped)) {
            x64_leave(&ctx);
            printf("%s, rodada %d: parou: %s\n", test->name, round, trap_message);
            return 1;
        }
        x64_enter(&ctx);
        test->run(&ctx);
        x64_leave(&ctx);
        for (int i = 0; i < 16; ++i) if (cpu.gpr[i] != ctx.gpr[i]) {
            char name[16]; snprintf(name, sizeof name, "registrador %d", i);
            if (!bad++) show(test->name, round, name, cpu.gpr[i], ctx.gpr[i]);
        }
        for (int i = 0; i < 64; ++i) {
            const uint64_t a = recomp_vector(cpu.vec[i / 4].u64[i % 4], test->compare), b = recomp_vector(ctx.vec[i / 4].u64[i % 4], test->compare);
            char name[16]; snprintf(name, sizeof name, "xmm%d.%d", i / 4, i % 4);
            if (a != b && !(test->compare == APPROXIMATE && close_enough(a, b)) && !bad++) show(test->name, round, name, a, b);
        }
        for (int i = 0; i < 12; ++i)
            if (test->flags >> i & (x64_get_rflags(&cpu) ^ x64_get_rflags(&ctx)) >> i & 1 && !bad++)
                show(test->name, round, flag_names[i], x64_get_rflags(&cpu) >> i & 1, x64_get_rflags(&ctx) >> i & 1);
        for (int i = 0; i < MEMORY_SIZE; i += 8) {
            const uint64_t a = recomp_vector(X64_M64(memory + i), test->compare), b = recomp_vector(X64_M64(recomp_memory + i), test->compare);
            if (a != b && !bad++) show(test->name, round, "memoria", a, b);
        }
        if (test->fpu) {
            const uint64_t a = (uint64_t)cpu.fpu.used << 32 | (uint64_t)cpu.fpu.control << 16 | x64_fpu_status(&cpu);
            const uint64_t b = (uint64_t)ctx.fpu.used << 32 | (uint64_t)ctx.fpu.control << 16 | x64_fpu_status(&ctx);
            if (a != b && !bad++) show(test->name, round, "estado do x87", a, b);
            for (int i = 0; i < 8; ++i) {
                const X64F80 x = cpu.fpu.st[i], y = ctx.fpu.st[i];
                char name[16]; snprintf(name, sizeof name, "x87, %d", i);
                if (cpu.fpu.used >> i & 1 && (x.m != y.m || x.e != y.e) && !bad++) show(test->name, round, name, x.m, y.m);
            }
        }
        if (bad) return 1;
    }
    return 0;
}

static int run_program(int number, uint8_t *image, FILE *expected) {
    static _Alignas(64) uint8_t output[PROGRAM_OUTPUT], stack[STACK_SIZE];
    int bad = 0;
    for (int round = 0; round < PROGRAM_ROUNDS; ++round) {
        recomp_load(image);
        memset(output, 0, sizeof output);
        memset(&native_state, 0, sizeof native_state);
        native_state.mxcsr = X64_MXCSR_PS4;
        native_state.flags = 0x202;
        native_state.fpu.control = X64_FPU_CONTROL_PS4;
        native_state.fpu.tags = 0xffff;
        native_state.gpr[4] = (uint64_t)(uintptr_t)stack + STACK_SIZE - 72;
        X64_M64(native_state.gpr[4]) = (uint64_t)(uintptr_t)native_back;
        native_state.gpr[7] = (uint64_t)(uintptr_t)output;
        native_state.gpr[6] = recomp_seed(round);
        native_state.code = (uint64_t)(uintptr_t)image + programs[number].rva;
        native_run();
        const uint64_t cpu = recomp_output_hash(native_state.gpr[0], output);
        fprintf(expected, "%#llxull,", (unsigned long long)cpu);
        if (setjmp(trapped)) { printf("programa %s: parou: %s\n", programs[number].name, trap_message); return 1; }
        recomp_load(image);
        const uint64_t translated = recomp_run_program(image, number, round, output);
        if (cpu != translated && !bad++) show(programs[number].name, round, "programa", cpu, translated);
    }
    return bad != 0;
}

int main(int count, char **arguments) {
    FILE *expected = count > 1 ? fopen(arguments[1], "w") : NULL;
    uint8_t *code = executable(recomp_image_size() + 4096);
    if (!expected || !code) { printf("uso: native expected.inc\n"); return 1; }
    int bad_cases = 0, bad_programs = 0;
    /* NaN + NaN gives either of them: as two floats these are the same, and only one looks like a NaN as a double */
    if (recomp_vector(0x7ff00000ffffffff, ANY_NAN32) != recomp_vector(0x7fefffffffffffff, ANY_NAN32)) { printf("recomp_vector: NaN\n"); return 1; }
    fprintf(expected, "static const uint32_t expected_cases[] = {");
    for (int i = 0; i < case_count; ++i, fprintf(expected, "\n")) bad_cases += run_case(i, code, expected);
    fprintf(expected, "};\nstatic const uint64_t expected_programs[] = {");
    for (int i = 0; i < program_count; ++i, fprintf(expected, "\n")) bad_programs += run_program(i, code, expected);
    fprintf(expected, "};\n");
    printf("tradutor: %d de %d casos e %d de %d programas iguais a CPU\n", case_count - bad_cases, case_count,
           program_count - bad_programs, program_count);
    return fclose(expected) != 0 || bad_cases || bad_programs;
}
