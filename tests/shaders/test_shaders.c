/* SPDX-License-Identifier: GPL-2.0-or-later
 * The shaders of shaders.s, with the registers and the memory that a game would give them */
#include "test_shaders.h"
#include <string.h>

static const unsigned char code[] = {
#embed "shaders.bin"
};
enum { AT_IN = 0x4000, AT_OUT = 0x5000, AT_CONSTANTS = TEST_CONSTANTS, AT_TABLE = 0x6100, AT_CORNERS = TEST_CORNERS, AT_PICTURE = TEST_PICTURE };
enum { FETCH = 4, BONES = 8, FAR = 9 }; /* its place in the table of shaders.s, where it has no header */
static uint8_t *base;
static uint32_t registers[SHADER_REGISTERS];

int shader_can_read(uint64_t address, uint64_t size) {
    return address >= (uintptr_t)base && address + size <= (uintptr_t)base + TEST_MEMORY;
}
static uint64_t place(int which) { /* of a shader, in the order of shaders.s */
    uint32_t at;
    memcpy(&at, code + 4 * which, sizeof at);
    return (uintptr_t)base + at;
}

enum { FLOATS = 7, TWO_32 = 11, FOUR_32 = 14 }; /* the kinds of numbers in a buffer */
static void buffer(uint32_t *to, uint64_t address, uint32_t stride, uint32_t count, uint32_t data, uint32_t number) {
    to[0] = (uint32_t)address;
    to[1] = (uint32_t)(address >> 32) | stride << 16;
    to[2] = count;
    to[3] = 4 | 5 << 3 | 6 << 6 | 7 << 9 | number << 12 | data << 15; /* x, y, z, w */
}

void test_shaders_start(void *memory, const uint32_t **in, uint32_t **out) {
    base = memory;
    memset(base, 0, TEST_MEMORY);
    memcpy(base, code, sizeof code);
    uint32_t *numbers = (uint32_t *)(base + AT_IN), next = 0x12345678;
    for (int i = 0; i < NUMBERS; ++i) {
        next = next * 1664525 + 1013904223;
        numbers[i] = i % 4 == 3 ? next : (next >> 12) + 1;
    }
    memcpy(base + AT_CONSTANTS, (const float[]){0.5f, 0.5f, 0.25f, 0}, 16);
    buffer((uint32_t *)(base + AT_TABLE), (uintptr_t)base + AT_CORNERS, 24, 4, TWO_32, FLOATS);
    buffer((uint32_t *)(base + AT_TABLE + 16), (uintptr_t)base + AT_CORNERS + 8, 24, 4, FOUR_32, FLOATS);
    *in = numbers;
    *out = (uint32_t *)(base + AT_OUT);
}

static void set(uint32_t first, int count, const uint32_t *values) { memcpy(registers + first, values, (size_t)count * 4); }

static void in_and_out(uint32_t *to, int which, uint32_t from, uint32_t out, uint32_t count) {
    const int rows = which == BONES;
    buffer(to, (uintptr_t)base + from, rows ? 16 : 4, count, rows ? FOUR_32 : 4, rows ? FLOATS : 4);
    buffer(to + 4, (uintptr_t)base + out, rows ? 16 : 4, count, rows ? FOUR_32 : 4, rows ? FLOATS : 4);
}
static void fill(int which) {
    enum { PS = 0x2c08, VS = 0x2c48, CS = 0x2e00, SIZES = 3 << 18 /* 64 bit floats keep the small ones */, VGPRS = 7, SGPRS = 2 << 6 };
    const TestShader *shader = &test_shaders[which];
    const uint64_t program = place(which < FETCH ? which : which + 1) >> 8;
    uint32_t data[16] = {0};
    if (shader->stage == SHADER_COMPUTE) {
        in_and_out(data, which, AT_IN, AT_OUT, which == BONES ? NUMBERS / 4 : NUMBERS);
        set(CS + 1, 3, (const uint32_t[]){(which == BONES ? NUMBERS / 4 : NUMBERS) / GROUP, 1, 1});
        set(CS + 7, 3, (const uint32_t[]){GROUP, 1, 1});
        set(CS + 0x0c, 2, (const uint32_t[]){(uint32_t)program, (uint32_t)(program >> 32)});
        set(CS + 0x12, 2, (const uint32_t[]){SIZES | VGPRS | SGPRS, 8 << 1 | 1 << 7 | 1 << 15}); /* 8 of data, the group's x, 512 bytes */
        set(CS + 0x40, 16, data);
    } else if (shader->stage == SHADER_VERTEX) {
        const uint64_t fetch = place(FETCH), table = (uintptr_t)base + AT_TABLE;
        memcpy(data, &fetch, 8);
        memcpy(data + 2, &table, 8);
        buffer(data + 4, (uintptr_t)base + AT_CONSTANTS, 16, 1, 14, 7);
        set(VS, 4, (const uint32_t[]){(uint32_t)program, (uint32_t)(program >> 32), SIZES | VGPRS | SGPRS, 8 << 1});
        set(VS + 4, 16, data);
        registers[0xa1b1] = 1 << 1; /* two parameters */
        registers[0xa1c3] = 4;      /* the position has four numbers */
    } else {
        const int light = !strcmp(shader->name, "light"), picture = light || !strcmp(shader->name, "picture");
        const uint64_t image = ((uintptr_t)base + AT_PICTURE) >> 8;
        if (picture) { /* 16x16, RGBA of 8 bits, linear; the sampler repeats and smooths */
            const uint32_t words[12] = {(uint32_t)image, (uint32_t)(image >> 32) | 10 << 20, 15 | 15 << 14, 4 | 5 << 3 | 6 << 6 | 7 << 9 | 8 << 20 | 9u << 28,
                                        15 << 13, 0, 0, 0, 0, 0xfff000, 5 << 20, 0};
            memcpy(data, words, sizeof words);
            if (light) { /* the constants are the second thing in a table, and the registers only say where it is */
                const uint64_t table = (uintptr_t)base + TEST_LIGHT_TABLE;
                memcpy(data + 12, &table, 8);
                buffer((uint32_t *)(base + TEST_LIGHT_TABLE + 16), (uintptr_t)base + TEST_LIGHT, 16, 1, 14, 7);
            }
        }
        set(PS, 4, (const uint32_t[]){(uint32_t)program, (uint32_t)(program >> 32), SIZES | VGPRS | SGPRS, (light ? 14 : picture ? 12 : 0) << 1});
        set(PS + 4, 16, data);
        registers[0xa191] = 0;
        registers[0xa192] = 1;
        registers[0xa1b3] = registers[0xa1b4] = 1 << 1; /* where in the triangle, from the center of the pixel */
        registers[0xa1b6] = picture ? 2 : 1;
        registers[0xa1c5] = picture && !light ? 4 : 9; /* what it writes: four halves, or four floats */
        registers[0xa08e] = registers[0xa08f] = 15;
        registers[0xa318] = (uint32_t)(((uintptr_t)base + AT_PICTURE) >> 8);
        registers[0xa31c] = 10 << 2; /* RGBA of 8 bits */
    }
}
char *test_shader_glsl(int which, char *error, size_t size) {
    memset(registers, 0, sizeof registers);
    fill(which);
    return shader_translate(registers, test_shaders[which].stage, error, size);
}
uint32_t *test_shader_draw(int pixel) {
    memset(registers, 0, sizeof registers);
    fill(3);
    fill(pixel);
    return registers;
}

uint32_t *test_shader_dispatch(int which, uint32_t from, uint32_t to, uint32_t count) {
    memset(registers, 0, sizeof registers);
    fill(which);
    in_and_out(registers + 0x2e40, which, from, to, count);
    registers[0x2e01] = (count + GROUP - 1) / GROUP;
    return registers;
}

static uint32_t turn(uint32_t v) { return v >> 13 | v << 19; }
uint32_t test_shader_answer(int which, const uint32_t *in, int i) {
    const uint32_t n = in[i];
    if (which == BONES) {
        uint32_t mixed = n;
        for (int shift = 0, part = i % 4; shift < 16; shift += 4) {
            const uint32_t *bone = in + (in[i - part] >> shift & 15) * 16 + part;
            mixed = ((mixed + bone[0]) ^ bone[4]) + bone[8];
            if (part < 3) mixed ^= bone[12];
        }
        return mixed;
    }
    if (which == FAR) {
        const uint32_t from = n >> (i & 31) & 0x3fffffff;
        return in[from < NUMBERS ? from : NUMBERS - 1];
    }
    if (which == 1) {
        uint32_t steps = 0;
        for (uint32_t v = n & 0xffff; v > 1; ++steps) v = v & 1 ? v * 3 + 1 : v >> 1;
        return steps;
    }
    if (which == 2) {
        const float twice = (float)(n & 7) * 2, more = twice + 3; /* zero wins */
        const float less = n & 7 ? -(float)(n & 7) : 0; /* and not -0, which GCC for the Switch makes of 0 - (float)0 */
        uint32_t bits[3];
        memcpy(bits, &twice, 4);
        memcpy(bits + 1, &more, 4);
        memcpy(bits + 2, &less, 4);
        return in[i / GROUP * GROUP + GROUP - 1 - i % GROUP] - n + bits[0] + bits[1] + bits[2] + (n & 7 ? 0x7f800000 : 0);
    }
    const uint32_t middle = n >> 4 & 511, mixed = turn(n * n ^ 0x5bd1e995);
    const uint32_t real = (uint32_t)(((float)middle * 0.5f + 2.0f) * 2.0f), high = (uint32_t)((uint64_t)n * 0x10001 >> 32);
    const uint64_t first = (uint64_t)real + high;
    const uint32_t sum = (uint32_t)first + mixed + (uint32_t)(first >> 32);
    const uint32_t other = n * 0x2545f491u, tiny = n ^ (n & 0x800fffffu) ^ 0x80000000u; /* the same double, the other sign */
    const uint64_t a = (uint64_t)((n & 0x8fffffffu) | 0x30000000u) << 32 | other, b = (uint64_t)((other & 0x8fffffffu) | 0x30000000u) << 32 | n;
    double da, db;
    memcpy(&da, &a, 8);
    memcpy(&db, &b, 8);
    const uint64_t larger = da >= db ? a : b;
    return sum + ((int32_t)n < 0 ? middle : sum) + tiny + ((uint32_t)larger ^ (uint32_t)(larger >> 32));
}
