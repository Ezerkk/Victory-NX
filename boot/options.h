/* SPDX-License-Identifier: GPL-2.0-or-later
 * What who plays chooses, in a small text file of the card. The menu (menu.h) writes it. */
#ifndef VICTORY_OPTIONS_H
#define VICTORY_OPTIONS_H
#include <stdbool.h>
#include <stddef.h>
enum { FILTER_BILINEAR, FILTER_SHARP, FILTER_SGSR, FILTER_FSR, FILTERS };
enum { LANGUAGE_CONSOLE = -1, LANGUAGE_ENGLISH = 1, LANGUAGE_FRENCH, LANGUAGE_BRAZIL = 17, LANGUAGE_SPANISH = 20 /* of Latin America */ }; /* the ones that the game has: it takes any other for English */
typedef struct {
    int handheld, docked; /* lines of the image, out of the dock and in it: 720, 1080 or 1440 */
    int anisotropy;       /* 1, as the game asks, or 2, 4, 8 or 16 for every texture that has smaller versions */
    int filter;           /* from the image to the screen */
    int language;         /* the number that the PS4 gives it, which the program asks for when it starts; or LANGUAGE_CONSOLE */
    int between;          /* 1: a frame made between each two of the game (video_between) */
} Options;
#define OPTIONS_START ((Options){720, 1080, 1, FILTER_BILINEAR, LANGUAGE_CONSOLE, 0})
/* The next one of what each may be, or the one before it, all around */
typedef enum { OPTION_HANDHELD, OPTION_DOCKED, OPTION_ANISOTROPY, OPTION_FILTER, OPTION_BETWEEN, OPTION_LANGUAGE, OPTION_COUNT } Option;
void options_step(Options *options, Option which, int by);
/* For the game, the language that the Switch has, which is a number of its SetLanguage: the nearest of the ones above */
int options_language(int of_switch);
/* The lines `name=value` of the text. What is not known stays as it was, and false */
bool options_read(Options *options, const char *text);
/* The whole text of the file. False: it does not fit */
bool options_write(const Options *options, char *text, size_t size);
/* From the file, which is made if it is not there; and to it. What it says goes to the output */
Options options_load(const char *path);
bool options_save(const Options *options, const char *path);
#endif
