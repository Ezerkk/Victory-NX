/* SPDX-License-Identifier: GPL-2.0-or-later
 * Translates the shaders of shaders.s on the PC: FOLDER/NAME.glsl, for build.sh to compile */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include "test_shaders.h"

int main(int count, char **arguments) {
    static const char *const expected[SHADERS][4] = {
        {"local_size_x = 64", "buffer", "binding = 1"}, {"local_size_x = 64", "if (", "for (;;)"}, {"shared uint", "barrier();"},
        {"gl_Position", "layout(location = 0) in", "layout(location = 1) in", "layout(location = 1) out"},
        {"layout(location = 0) in", "layout(location = 0) out"}, {"texture(tex0", "\n    {\n        discard;\n    }\n", "layout(location = 1) in"},
    };
    void *memory = NULL;
    for (uintptr_t at = 1ull << 36; !memory && at < 1ull << 40; at += 1 << 26) memory = VirtualAlloc((void *)at, TEST_MEMORY, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (count != 2 || !memory) return 2;
    const uint32_t *in;
    uint32_t *out;
    test_shaders_start(memory, &in, &out);
    int bad = 0;
    for (int i = 0; i < SHADERS; ++i) {
        char error[256] = "", path[512];
        char *glsl = test_shader_glsl(i, error, sizeof error);
        if (!glsl) { printf("%s: %s\n", test_shaders[i].name, error); bad = 1; continue; }
        snprintf(path, sizeof path, "%s/%s.glsl", arguments[1], test_shaders[i].name);
        FILE *file = fopen(path, "wb");
        if (!file) return 2;
        fputs(glsl, file);
        fclose(file);
        for (int j = 0; j < 4 && expected[i][j]; ++j)
            if (!strstr(glsl, expected[i][j])) { printf("%s: falta '%s'\n", test_shaders[i].name, expected[i][j]); bad = 1; }
        free(glsl);
    }
    uint32_t sum = 0;
    for (int i = 0; i < 3 * NUMBERS; ++i) sum = sum * 31 + test_shader_answer(i / NUMBERS, in, i % NUMBERS);
    printf("respostas dos shaders de cálculo: %08x\n", sum);
    return bad;
}
