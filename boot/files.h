/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef VICTORY_FILES_H
#define VICTORY_FILES_H
/* Gives what goes in the place of a function of the system: one that also takes note, or the same one */
void (*files_watch(const char *name, void (*function)(void)))(void);
void files_report(void); /* since the last time */
#endif
