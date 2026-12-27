/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "options.h"
#include <stdio.h>
#include <string.h>

static const char layout[] =
    "# Victory-Nx: opções. O menu do jogo (segure - e aperte o analógico direito) muda este arquivo.\n"
    "# Para mudar aqui, feche o jogo antes.\n"
    "# Resolução em que o jogo é desenhado, fora da dock e nela: 720, 1080 ou 1440.\n"
    "# Quanto maior, mais bonita a imagem e mais trabalho para a placa de vídeo.\n"
    "resolucao_portatil=%s\n"
    "resolucao_tv=%s\n"
    "# Filtro anisotrópico das texturas: 1 (como o jogo pede), 2, 4, 8 ou 16.\n"
    "anisotropico=%s\n"
    "# Da imagem para a tela: bilinear, nitidez, sgsr ou fsr.\n"
    "filtro=%s\n"
    "# Um quadro calculado entre cada dois do jogo: nao ou sim. Precisa do limitlessnx-network.pack nesta pasta.\n"
    "quadros_gerados=%s\n"
    "# Idioma dos textos: console (o do Switch), portugues, ingles, espanhol ou frances.\n"
    "idioma=%s\n";
typedef struct { const char *text; int value; } Value;
static const struct { const char *name; size_t at; int count; Value values[5]; } known[OPTION_COUNT] = {
    [OPTION_HANDHELD] = {"resolucao_portatil", offsetof(Options, handheld), 3, {{"720", 720}, {"1080", 1080}, {"1440", 1440}}},
    [OPTION_DOCKED] = {"resolucao_tv", offsetof(Options, docked), 3, {{"720", 720}, {"1080", 1080}, {"1440", 1440}}},
    [OPTION_ANISOTROPY] = {"anisotropico", offsetof(Options, anisotropy), 5, {{"1", 1}, {"2", 2}, {"4", 4}, {"8", 8}, {"16", 16}}},
    [OPTION_FILTER] = {"filtro", offsetof(Options, filter), FILTERS, {{"bilinear", FILTER_BILINEAR}, {"nitidez", FILTER_SHARP}, {"sgsr", FILTER_SGSR}, {"fsr", FILTER_FSR}}},
    [OPTION_BETWEEN] = {"quadros_gerados", offsetof(Options, between), 2, {{"nao", 0}, {"sim", 1}}},
    [OPTION_LANGUAGE] = {"idioma", offsetof(Options, language), 5, {{"console", LANGUAGE_CONSOLE}, {"portugues", LANGUAGE_BRAZIL}, {"ingles", LANGUAGE_ENGLISH}, {"espanhol", LANGUAGE_SPANISH},
                                                                    {"frances", LANGUAGE_FRENCH}}}};
int options_language(int of_switch) {
    switch (of_switch) {
    case 2: case 13: return LANGUAGE_FRENCH;  /* and the one of Canada */
    case 5: case 14: return LANGUAGE_SPANISH; /* of Spain and of Latin America */
    case 9: case 17: return LANGUAGE_BRAZIL;  /* of Portugal and of Brazil */
    default: return LANGUAGE_ENGLISH;
    }
}
static int *of(Options *options, int which) { return (int *)((char *)options + known[which].at); }
static int place(const Options *options, int which) { /* of its value in the list */
    for (int i = 0; i < known[which].count; ++i) if (known[which].values[i].value == *of((Options *)options, which)) return i;
    return 0;
}
void options_step(Options *options, Option which, int by) {
    const int count = known[which].count;
    *of(options, which) = known[which].values[(place(options, which) + by % count + count) % count].value;
}

static bool blank(char c) { return c == ' ' || c == '\t' || c == '\r'; }
static void trim(const char **text, size_t *size) {
    while (*size && blank(**text)) ++*text, --*size;
    while (*size && blank((*text)[*size - 1])) --*size;
}
static bool is(const char *text, size_t size, const char *what) { return size == strlen(what) && !memcmp(text, what, size); }
static bool one(Options *options, const char *line, size_t size) {
    trim(&line, &size);
    if (!size || *line == '#') return true;
    const char *equal = memchr(line, '=', size), *value = equal + 1;
    if (!equal) return false;
    size_t name_size = (size_t)(equal - line), value_size = size - name_size - 1;
    trim(&line, &name_size);
    trim(&value, &value_size);
    if (is(line, name_size, "resolucao")) return true; /* of the first versions, for both: the dock has its own now */
    for (int which = 0; which < OPTION_COUNT; ++which) {
        if (!is(line, name_size, known[which].name)) continue;
        if (which <= OPTION_DOCKED && value_size && (value[value_size - 1] | 32) == 'p') --value_size;
        for (int i = 0; i < known[which].count; ++i) {
            if (!is(value, value_size, known[which].values[i].text)) continue;
            *of(options, which) = known[which].values[i].value;
            return true;
        }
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
bool options_write(const Options *options, char *text, size_t size) {
    const char *values[OPTION_COUNT];
    for (int i = 0; i < OPTION_COUNT; ++i) values[i] = known[i].values[place(options, i)].text;
    const int length = snprintf(text, size, layout, values[OPTION_HANDHELD], values[OPTION_DOCKED], values[OPTION_ANISOTROPY], values[OPTION_FILTER], values[OPTION_BETWEEN], values[OPTION_LANGUAGE]);
    return length > 0 && (size_t)length < size;
}
bool options_save(const Options *options, const char *path) {
    char text[2048];
    FILE *file = options_write(options, text, sizeof text) ? fopen(path, "wb") : NULL;
    bool good = file && fwrite(text, 1, strlen(text), file) == strlen(text);
    if (file && fclose(file)) good = false;
    printf("opções: %s %s\n", good ? "salvei" : "não consegui salvar", path);
    return good;
}
Options options_load(const char *path) {
    Options options = OPTIONS_START;
    FILE *file = fopen(path, "rb");
    if (!file) options_save(&options, path);
    else {
        char text[4096];
        text[fread(text, 1, sizeof text - 1, file)] = 0;
        fclose(file);
        if (!options_read(&options, text)) printf("opções: há uma linha que não entendi em %s\n", path);
    }
    printf("opções: resolução %d no portátil e %d na TV, anisotrópico %d, filtro %s, quadros gerados %s, idioma %s\n", options.handheld, options.docked, options.anisotropy, known[OPTION_FILTER].values[place(&options, OPTION_FILTER)].text,
           known[OPTION_BETWEEN].values[place(&options, OPTION_BETWEEN)].text,
           known[OPTION_LANGUAGE].values[place(&options, OPTION_LANGUAGE)].text);
    return options;
}
