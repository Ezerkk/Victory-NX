/* SPDX-License-Identifier: GPL-2.0-or-later
 * What who plays chooses, in a small text file of the card. */
#ifndef VICTORY_OPTIONS_H
#define VICTORY_OPTIONS_H
#include <stdbool.h>
typedef struct { int lines; } Options; /* of the image: 720, 1080 or 1440 */
#define OPTIONS_START ((Options){720})
/* The lines `name=value` of the text. What is not known stays as it was, and false */
bool options_read(Options *options, const char *text);
/* From the file, which is made if it is not there. What it says goes to the output */
Options options_load(const char *path);
#endif
