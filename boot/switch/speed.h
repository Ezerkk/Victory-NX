/* SPDX-License-Identifier: GPL-2.0-or-later
 * How fast the video card works, out of the dock. */
#ifndef VICTORY_SPEED_H
#define VICTORY_SPEED_H
void speed_start(void);  /* asks the system for the mode the program runs in */
void speed_report(void); /* how fast it is now */
void speed_end(void);    /* back to what it was */
#endif
