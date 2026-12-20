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
/* The module for deko3d (free it) of what shader_translate gave, or NULL. The compiler may have something to say of either.
 * In libuam.a; any thread may call it, one at a time is served. */
void *shader_compile(const char *glsl, int stage, size_t *size, char *messages, size_t messages_size);
/* Is this memory of the program? The translator follows its pointers. Given by who uses the library. */
int shader_can_read(uint64_t address, uint64_t size);
#ifdef __cplusplus
}
#endif
#endif
