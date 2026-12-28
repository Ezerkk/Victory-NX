/* SPDX-License-Identifier: GPL-2.0-or-later
 * The frames per second for who shows them over the game, if the console has SaltyNX (boot/fps.h) */
#ifndef FPS_SHARED_H
#define FPS_SHARED_H
void fps_start(void); /* asks SaltyNX for the memory. Before there is another thread */
#include <stdint.h>
/* An image went to the screen, drawn with this size, or 0 if it is not known. From one thread at a time */
void fps_shown(uint32_t width, uint32_t height);
#endif
