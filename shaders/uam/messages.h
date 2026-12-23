/* SPDX-License-Identifier: GPL-2.0-or-later
 * Included before each source of UAM: what it says on stderr goes to who asked for the shader */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h> /* all of them before the names change */
#include "../shaders.h" /* ZERO_WINS */
#ifdef __cplusplus
extern "C"
#else
extern
#endif
int uam_say(FILE *file, const char *format, ...);
#define fprintf uam_say
#ifdef _WIN32
#define strndup uam_strndup /* UAM has its own, and so does MinGW now */
#endif
