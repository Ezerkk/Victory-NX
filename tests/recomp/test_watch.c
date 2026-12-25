/* SPDX-License-Identifier: GPL-2.0-or-later
 * The programs translated with recomp.py --watch, which compares each register that an instruction reads with what the CPU
 * would have there. The answers have to be the same, and what differs only registers that nobody gave a value to. */
#include "../check.h"
#include "runner.h"
#include "x64image.h"
#include "expected.inc"
#include <stdlib.h>
#include <string.h>

const Case cases[1];
const int case_count = 0;

void x64_trap(X64Ctx *ctx, uint64_t address, const char *what) {
    printf("parou em %#llx: %s\n", (unsigned long long)(address - ctx->image_base), what);
    exit(1);
}

int main(void) {
    static _Alignas(4096) uint8_t image[1 << 16];
    static _Alignas(64) uint8_t output[PROGRAM_OUTPUT];
    for (int i = 0; i < program_count; ++i) {
        for (int round = 0; round < PROGRAM_ROUNDS; ++round) {
            recomp_load(image);
            CHECK_EQ(recomp_run_program(image, i, round, output), expected_programs[i * PROGRAM_ROUNDS + round]);
        }
    }
    /* That it does see one, and gives the right value back */
    X64Ctx here = {.truth = {.rbx = 5}}, *const ctx = &here;
    uint64_t rbx = 4;
    X64_SAW(0x1234, "-", 0, rbx);
    CHECK_EQ(rbx, 5);
    printf("conferência dos registradores: %d programas ok\n", program_count);
    return 0;
}
