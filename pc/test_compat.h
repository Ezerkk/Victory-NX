/* SPDX-License-Identifier: GPL-2.0-or-later
 * Force-included into the PS4 Core tests that were written for Linux, so they build on Windows
 * unmodified. The names used by the GPU library itself come from the core's own headers. */
#ifndef VICTORY_TEST_COMPAT_H
#define VICTORY_TEST_COMPAT_H
#include <io.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static inline int setenv(const char *name, const char *value, int overwrite) {
    return !overwrite && getenv(name) ? 0 : _putenv_s(name, value);
}
static inline int unsetenv(const char *name) { return _putenv_s(name, ""); }
/* There is no /tmp, and tmpfile() wants the root of the drive: both use the current folder. */
static inline int compat_test_mkstemp(char *path) {
    if (!strncmp(path, "/tmp/", 5)) memmove(path, path + 5, strlen(path + 5) + 1);
    return mkstemp(path);
}
static inline FILE *compat_test_tmpfile(void) {
    char name[] = "tmpfile-XXXXXX";
    int fd = mkstemp(name);
    return fd < 0 ? NULL : _fdopen(fd, "w+b");
}
#define mkstemp compat_test_mkstemp
#define tmpfile compat_test_tmpfile
#endif
