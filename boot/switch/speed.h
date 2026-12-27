/* SPDX-License-Identifier: GPL-2.0-or-later
 * How fast the console works, among the modes that its system has for everyone. */
#ifndef VICTORY_SPEED_H
#define VICTORY_SPEED_H
#include <stdbool.h>
void speed_start(void);  /* asks the system for the mode the program runs in */
void speed_load(bool on); /* the image stands still until something is ready: the processor in its mode for loading. From one thread */
void speed_report(void); /* how fast it is now */
void speed_end(void);    /* back to what it was */
#endif
