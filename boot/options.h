/* SPDX-License-Identifier: GPL-2.0-or-later
 * What who plays chooses, in a small text file of the card. The menu (menu.h) writes it. */
#ifndef VICTORY_OPTIONS_H
#define VICTORY_OPTIONS_H
#include <stdbool.h>
#include <stddef.h>
enum { FILTER_BILINEAR, FILTER_FSR, FILTERS };
typedef struct {
    int handheld, docked; /* lines of the image, out of the dock and in it: 720, 1080 or 1440 */
    int anisotropy;       /* 1, as the game asks, or 2, 4, 8 or 16 for every texture that has smaller versions */
    int filter;           /* from the image to the screen */
} Options;
#define OPTIONS_START ((Options){720, 1080, 1, FILTER_BILINEAR})
/* The next one of what each may be, or the one before it, all around */
typedef enum { OPTION_HANDHELD, OPTION_DOCKED, OPTION_ANISOTROPY, OPTION_FILTER, OPTION_COUNT } Option;
void options_step(Options *options, Option which, int by);
/* The lines `name=value` of the text. What is not known stays as it was, and false */
bool options_read(Options *options, const char *text);
/* The whole text of the file. False: it does not fit */
bool options_write(const Options *options, char *text, size_t size);
/* From the file, which is made if it is not there; and to it. What it says goes to the output */
Options options_load(const char *path);
bool options_save(const Options *options, const char *path);
#endif
