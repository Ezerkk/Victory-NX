/* SPDX-License-Identifier: GPL-2.0-or-later
 * The video card of the PS4 on the one of the Switch, from C */
#ifndef VIDEO_H
#define VIDEO_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* One level of a texture, every slice, as rows of pixels, from the eight words that describe it to the PS4. Gives its size,
 * 0 if it cannot be read, and writes nothing if it does not fit. shader_can_read (shaders.h) says where memory is. */
size_t texture_level(const uint32_t words[8], unsigned level, void *to, size_t size);
#ifdef __cplusplus
}
#endif
#endif
