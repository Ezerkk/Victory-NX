/* SPDX-License-Identifier: GPL-2.0-or-later
 * The shaders of shaders.s, with the registers and the memory that a game would give them */
#ifndef TEST_SHADERS_H
#define TEST_SHADERS_H
#include <stdint.h>
#include "shaders.h"

enum { NUMBERS = 256, GROUP = 64, SHADERS = 10 };
typedef struct { const char *name; int stage; } TestShader;
static const TestShader test_shaders[SHADERS] = { /* the three first are computed and compared */
    {"sums", SHADER_COMPUTE}, {"steps", SHADER_COMPUTE}, {"groups", SHADER_COMPUTE},
    {"corner", SHADER_VERTEX}, {"plain", SHADER_PIXEL}, {"picture", SHADER_PIXEL}, {"light", SHADER_PIXEL},
    {"half", SHADER_COMPUTE}, {"bones", SHADER_COMPUTE}, /* bones: also compared, with NUMBERS / 4 rows of four */
    {"far", SHADER_COMPUTE}, /* what is past the end of a buffer: the last number of it is read, and nothing is written */
};
enum { TEST_MEMORY = 1 << 18 };
/* Puts everything in `memory` (TEST_MEMORY bytes, aligned to 256, with an address of 40 bits) */
void test_shaders_start(void *memory, const uint32_t **in, uint32_t **out);
/* Fills the registers of one, and translates it */
char *test_shader_glsl(int which, char *error, size_t size);
/* The registers of a draw, without its surfaces: the vertex shader is `corner` and the one of pixels is `pixel`. The places
 * are from the start of the memory: the four corners (6 floats each), the 4 constants, the 3 of `light`, and the picture of 16x16. */
enum { TEST_CONSTANTS = 0x6000, TEST_LIGHT = 0x6200, TEST_LIGHT_TABLE = 0x6300, TEST_CORNERS = 0x7000, TEST_PICTURE = 0x8000, TEST_FREE = 0x9000, TEST_LARGE = 0x10000, TEST_PIXEL_DATA = 0x2c0c };
uint32_t *test_shader_draw(int pixel);
/* The registers to compute `count` numbers of 4 bytes (of 16 in `bones`), from a place of the memory to another one */
uint32_t *test_shader_dispatch(int which, uint32_t from, uint32_t to, uint32_t count);
/* What a compute shader has to answer */
uint32_t test_shader_answer(int which, const uint32_t *in, int i);
#endif
