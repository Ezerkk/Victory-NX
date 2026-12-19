/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef VICTORY_GRAPHICS_H
#define VICTORY_GRAPHICS_H
#include <stdbool.h>
#include <stdint.h>

/* Starts deko3d and loads the shaders from romfs. False: a shader is missing. */
bool graphics_start(void);
uint32_t *graphics_page(void);      /* the pixels of the page (see page.h) */
void graphics_update_page(void);    /* sends them to the GPU */
void graphics_frame(float seconds); /* draws and shows one frame */
void graphics_stop(void);
#endif
