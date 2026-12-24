/* SPDX-License-Identifier: GPL-2.0-or-later
 * Shaders of the PS4 for the Switch, from C */
#ifndef SHADERS_H
#define SHADERS_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum { SHADER_VERTEX, SHADER_PIXEL, SHADER_COMPUTE, SHADER_GEOMETRY /* only to compile */, SHADER_REGISTERS = 0xd000 };

/* GLSL (free it) of the stage that the registers choose, or NULL and why. `registers`: the SHADER_REGISTERS of the video
 * card, at their own numbers (0x2c00: of the shaders, 0xa000: of the drawing). */
char *shader_translate(const uint32_t *registers, int stage, char *error, size_t size);
/* Where the buffer `number` of that stage is in the program's memory, found by the registers and the tables they point at:
 * 0 if there is none. For the tests. */
uint64_t shader_buffer(const uint32_t *registers, int stage, unsigned number);
/* The position (x, y, z and w) that the vertex shader gives to a corner, found without running it: 0 if it is not that simple.
 * inputs: 4 numbers for each location; constants: the ones of its buffer, whichever it is. For the tests. */
int shader_position(const uint32_t *registers, const float *inputs, const float *constants, float to[4]);
/* Translates, puts it in bytes as for the card (saved.h), and reads it again: how many bytes, or 0 if anything came back
 * different. For the tests. */
size_t shader_saved(const uint32_t *registers, int stage);
/* fma() with this third number, of almost nothing, is a product where zero wins: zero, also with infinity or what is not a
 * number. shader_compile() has one instruction for it; in any other compiler, only those two are different. */
#define ZERO_WINS 0x00800001u
/* At the end of a shader, for shader_compile(): what it reads from storage buffers goes through the cache that is near to
 * it. Without it, each reading goes to the farther one, that all share. The answers are the same. */
#define SHADER_NEAR "// near\n"
/* The same, to compare: without the main optimizations of Ounce2NX; and with each instruction only after all that came
 * before it ended, so that no wait between them can be wrong */
#define SHADER_PLAIN "// plain\n"
#define SHADER_SLOW "// slow\n"
/* The module for deko3d (free it) of what shader_translate gave, or NULL. The compiler may have something to say of either.
 * In libuam.a; any thread may call it, one at a time is served. */
void *shader_compile(const char *glsl, int stage, size_t *size, char *messages, size_t messages_size);
/* Is this memory of the program? The translator follows its pointers. Given by who uses the library. */
int shader_can_read(uint64_t address, uint64_t size);
#ifdef __cplusplus
}
#endif
#endif
