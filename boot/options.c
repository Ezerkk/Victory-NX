/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "options.h"
#include <stdio.h>
#include <string.h>

static const char start[] =
    "# Victory-Nx: opções. Feche o jogo, mude aqui e abra de novo.\n"
    "# Resolução em que o jogo é desenhado: 720, 1080 ou 1440.\n"
    "# Acima de 720 a imagem fica melhor, e a placa de vídeo trabalha muito mais: é para quem usa overclock.\n"
    "resolucao=720\n";

static bool blank(char c) { return c == ' ' || c == '\t' || c == '\r'; }
static bool one(Options *options, const char *line, size_t size) {
    while (size && blank(*line)) ++line, --size;
    while (size && blank(line[size - 1])) --size;
    if (!size || *line == '#') return true;
    static const char name[] = "resolucao";
    const size_t length = sizeof name - 1;
    if (size <= length || memcmp(line, name, length)) return false;
    line += length, size -= length;
    while (size && blank(*line)) ++line, --size;
    if (!size || *line != '=') return false;
    ++line, --size;
    while (size && blank(*line)) ++line, --size;
    static const struct { const char *text; int lines; } known[] = {{"720", 720}, {"1080", 1080}, {"1440", 1440}};
    for (size_t i = 0; i < sizeof known / sizeof *known; ++i) {
        const size_t digits = strlen(known[i].text);
        if (size < digits || memcmp(line, known[i].text, digits) || (size > digits && !(size == digits + 1 && (line[digits] == 'p' || line[digits] == 'P')))) continue;
        options->lines = known[i].lines;
        return true;
    }
    return false;
}
bool options_read(Options *options, const char *text) {
    bool good = true;
    if (!strncmp(text, "\xef\xbb\xbf", 3)) text += 3; /* some editors put it there */
    for (;;) {
        const size_t size = strcspn(text, "\n");
        good &= one(options, text, size);
        if (!text[size]) return good;
        text += size + 1;
    }
}
Options options_load(const char *path) {
    Options options = OPTIONS_START;
    FILE *file = fopen(path, "rb");
    if (!file) {
        file = fopen(path, "wb");
        const bool made = file && fwrite(start, 1, sizeof start - 1, file) == sizeof start - 1;
        if (file) fclose(file);
        printf("opções: %s %s\n", made ? "criei" : "não consegui criar", path);
    } else {
        char text[4096];
        text[fread(text, 1, sizeof text - 1, file)] = 0;
        fclose(file);
        if (!options_read(&options, text)) printf("opções: há uma linha que não entendi em %s\n", path);
    }
    printf("opções: resolução %d\n", options.lines);
    return options;
}
