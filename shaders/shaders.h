/* SPDX-License-Identifier: GPL-2.0-or-later
 * Shaders of the PS4 for the Switch, from C */
#ifndef SHADERS_H
#define SHADERS_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum { SHADER_VERTEX, SHADER_PIXEL, SHADER_COMPUTE, SHADER_REGISTERS = 0xd000 };

/* GLSL (free it) of the stage that the registers choose, or NULL and why. `registers`: the SHADER_REGISTERS of the video
 * card, at their own numbers (0x2c00: of the shaders, 0xa000: of the drawing). */
char *shader_translate(const uint32_t *registers, int stage, char *error, size_t size);
/* Is this memory of the program? The translator follows its pointers. Given by who uses the library. */
int shader_can_read(uint64_t address, uint64_t size);
#ifdef __cplusplus
}
#endif
#endif
