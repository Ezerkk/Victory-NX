/* SPDX-License-Identifier: GPL-2.0-or-later
 * The translator's tests, shared by the PC, where the real CPU gives the answers, and by the Switch. */
#ifndef VICTORY_RECOMP_RUNNER_H
#define VICTORY_RECOMP_RUNNER_H
#include "x64ctx.h"

enum { ROUNDS = 24, MEMORY_SIZE = 1024, MEMORY_MIDDLE = MEMORY_SIZE / 2, STACK_SIZE = 1 << 16, PROGRAM_OUTPUT = 4096, PROGRAM_ROUNDS = 8 };
enum { PREPARE_NONE, PREPARE_COUNT, PREPARE_REPEAT, PREPARE_ALIGNED, PREPARE_DIVIDE, PREPARE_DIVIDE_SIGNED, PREPARE_REMAINDER };
enum { EXACT, ANY_NAN32, ANY_NAN64, APPROXIMATE };

typedef struct {
    const char *name;
    uint8_t code[16];
    uint8_t size;
    X64Func run;
    uint16_t pointers;     /* registers that start with an address of the memory */
    uint16_t pointers_out; /* and that still depend on it when the instruction ends */
    uint16_t small;        /* registers that start between -16 and 15: indexes (with PREPARE_ALIGNED, multiples of `argument`) */
    uint16_t flags;        /* the ones with a defined result */
    uint8_t prepare, argument;
    int32_t displacement;
    uint8_t compare;       /* ANY_NAN: which NaN comes out is not compared, in floats or doubles. APPROXIMATE: only on the PC */
    uint8_t fpu;           /* it uses the x87 unit: how many of its registers start empty, plus 1 */
} Case;
extern const Case cases[];
extern const int case_count;

/* tests/recomp/programs.c, translated */
typedef struct { const char *name; uint32_t rva; } ProgramTest;
extern const ProgramTest programs[];
extern const int program_count;

extern uint8_t recomp_memory[MEMORY_SIZE];
void recomp_prepare(const Case *test, int number, int round, X64Ctx *ctx); /* registers and recomp_memory */
uint32_t recomp_hash(const Case *test, const X64Ctx *ctx);                 /* of everything the case may change */
uint64_t recomp_vector(uint64_t lane, int compare);                        /* a lane without what is not compared */

size_t recomp_image_size(void);
void recomp_load(uint8_t *image);                                          /* the programs, as if just started */
uint64_t recomp_seed(int round);
uint64_t recomp_output_hash(uint64_t result, const uint8_t *output);
uint64_t recomp_run_program(uint8_t *image, int number, int round, uint8_t *output);
/* Any function of them, with a stack of STACK_SIZE. False: it did not give the registers back as they were */
int recomp_call(uint8_t *image, const X64Function *functions, uint64_t rva, uint8_t *stack, void *first, uint64_t second, uint64_t *result);
extern const uint64_t recomp_order_send, recomp_order_receive, recomp_order_send_data, recomp_order_receive_data;
extern const X64Function x64_functions[], x64_unordered_functions[]; /* the second without barriers, to compare */
extern const size_t x64_function_count;
#endif
