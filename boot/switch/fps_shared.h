/* SPDX-License-Identifier: GPL-2.0-or-later
 * The frames per second for who shows them over the game, if the console has SaltyNX (boot/fps.h) */
#ifndef FPS_SHARED_H
#define FPS_SHARED_H
void fps_start(void); /* asks SaltyNX for the memory. Before there is another thread */
void fps_shown(void); /* an image went to the screen. From one thread at a time */
#endif
