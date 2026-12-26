/* SPDX-License-Identifier: GPL-2.0-or-later
 * The file with what who plays chooses: what is wrong in it changes nothing. */
#include "options.h"
#include <stdio.h>
#define CHECK(...) do { if (!(__VA_ARGS__)) { printf("opções: falhou na linha %d: %s\n", __LINE__, #__VA_ARGS__); return 1; } } while (0)

static int lines_of(const char *text, bool good) {
    Options options = OPTIONS_START;
    return options_read(&options, text) == good ? options.lines : -1;
}
int main(int count, char **arguments) {
    if (count != 2) return 2;
    CHECK(lines_of("", true) == 720);
    CHECK(lines_of("resolucao=1080", true) == 1080);
    CHECK(lines_of("\xef\xbb\xbf# nota\r\n\r\n  resolucao = 1440p \r\n", true) == 1440);
    CHECK(lines_of("resolucao=1080\nresolucao=720\n", true) == 720);
    CHECK(lines_of("resolucao=10800\n", false) == 720);
    CHECK(lines_of("resolucao=\n", false) == 720);
    CHECK(lines_of("resolucao\n", false) == 720);
    CHECK(lines_of("resolucaox=1080\n", false) == 720);
    CHECK(lines_of("outra=1\nresolucao=1080\n", false) == 1080);
    remove(arguments[1]);
    CHECK(options_load(arguments[1]).lines == 720); /* made here */
    Options options = {1080};
    char text[1000] = "";
    FILE *file = fopen(arguments[1], "rb");
    CHECK(file);
    CHECK(fread(text, 1, sizeof text - 1, file) > 0);
    fclose(file);
    CHECK(options_read(&options, text) && options.lines == 720); /* and read again */
    CHECK(options_load(arguments[1]).lines == 720);
    puts("opções: ok");
    return 0;
}
