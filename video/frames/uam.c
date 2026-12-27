/* SPDX-License-Identifier: GPL-2.0-or-later
 * The shader compiler that goes inside the program (shaders/uam), as a command of the PC with the arguments of uam that
 * limitlessNX's converter uses: uam -s comp -o OUTPUT INPUT */
#include "../../shaders/shaders.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int count, char **words) {
    if (count != 6 || strcmp(words[1], "-s") || strcmp(words[2], "comp") || strcmp(words[3], "-o")) return fprintf(stderr, "uam -s comp -o SAIDA ENTRADA\n"), 2;
    FILE *file = fopen(words[5], "rb");
    if (!file) return fprintf(stderr, "não abriu: %s\n", words[5]), 1;
    enum { MOST = 1 << 22 };
    char *glsl = malloc(MOST + 1);
    size_t size = glsl ? fread(glsl, 1, MOST, file) : MOST;
    fclose(file);
    if (size == MOST) return fprintf(stderr, "grande demais\n"), 1;
    glsl[size] = 0;
    static char messages[4096];
    void *module = shader_compile(glsl, SHADER_COMPUTE, &size, messages, sizeof messages);
    if (*messages) fprintf(stderr, "%s\n", messages);
    if (!module) return 1;
    file = fopen(words[4], "wb");
    const size_t written = file ? fwrite(module, 1, size, file) : 0;
    return !file || fclose(file) || written != size;
}
