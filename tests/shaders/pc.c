/* SPDX-License-Identifier: GPL-2.0-or-later
 * Translates and compiles the shaders of shaders.s on the PC: FOLDER/NAME.glsl and FOLDER/NAME.dksh */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include "test_shaders.h"

/* How many products and sums of a compute module are the ones where zero wins */
static int zero_wins(const uint8_t *module, size_t size) {
    int count = 0;
    for (size_t at = 256; at + 32 <= size; at += 32)
        for (int i = 1; i < 4; ++i) { /* the first one of each four says when the others may start */
            uint64_t code;
            memcpy(&code, module + at + 8 * i, 8);
            count += (code >> 51 == 0x5c68 >> 3 && (code >> 44 & 3) == 2) || (code >> 55 == 0x5980 >> 7 && (code >> 53 & 3) == 2) || (code >> 55 == 0x3280 >> 7 && (code >> 53 & 3) == 2);
        }
    return count;
}
/* The readings (or writings) of memory of a compute module, of 4 << size bytes: 0, 1, 2 */
static int accesses(const uint8_t *module, size_t size, int writes, int kind) {
    int count = 0;
    for (size_t at = 256; at + 32 <= size; at += 32)
        for (int i = 1; i < 4; ++i) {
            uint64_t code;
            memcpy(&code, module + at + 8 * i, 8);
            const int close = code >> 51 == 0xeed0 >> 3, plain = code >> 61 == (writes ? 5 : 4); /* LDG; LD, ST */
            count += (plain && (int)(code >> 53 & 7) == 4 + kind) || (close && !writes && (int)(code >> 48 & 7) == 4 + kind);
        }
    return count;
}
/* `bones` reads and writes rows of 16 bytes at once, but only when both buffers start at a multiple of 16 */
static int rows(void) {
    enum { BONES = 8 };
    int bad = 0;
    for (int which = 0; which < 8; ++which) { /* the last four: SHADER_NEAR */
        char error[256] = "";
        size_t size = 0;
        char *glsl = shader_translate(test_shader_dispatch(BONES, TEST_LARGE + (which & 1) * 4, TEST_LARGE + 0x1000 + (which >> 1 & 1) * 8, 64), SHADER_COMPUTE, error, sizeof error);
        if (glsl && which > 3) glsl = strcat(realloc(glsl, strlen(glsl) + sizeof SHADER_NEAR), SHADER_NEAR);
        void *module = glsl ? shader_compile(glsl, SHADER_COMPUTE, &size, error, sizeof error) : NULL;
        const int wanted[2][3] = {{which & 1 ? 19 : 0, 0, which & 1 ? 0 : 5}, {which >> 1 & 1 ? 4 : 0, 0, which >> 1 & 1 ? 0 : 1}};
        for (int writes = 0; writes < 2; ++writes)
            for (int kind = 0; kind < 3; ++kind) {
                const int found = module ? accesses(module, size, writes, kind) : -1;
                if (found != wanted[writes][kind]) { printf("bones %d: %d %s de %d bytes, esperadas %d %s\n", which, found, writes ? "gravações" : "leituras", 4 << kind, wanted[writes][kind], error); bad = 1; }
            }
        free(module);
        free(glsl);
    }
    return bad;
}
static int compile(const char *folder, const char *name, const char *glsl, int stage) {
    char messages[512], path[512];
    size_t size;
    void *module = shader_compile(glsl, stage, &size, messages, sizeof messages);
    if (!module || size < 512 || size % 256 || memcmp(module, "DKSH", 4) || *messages) {
        printf("%s: módulo de %zu bytes, %s\n", name, size, messages);
        free(module);
        return 1;
    }
    if (!strcmp(name, "groups") && zero_wins(module, size) != 4) { printf("%s: %d contas em que zero vence, esperadas 4\n", name, zero_wins(module, size)); return 1; }
    snprintf(path, sizeof path, "%s/%s.dksh", folder, name);
    FILE *file = fopen(path, "wb");
    const int bad = !file || fwrite(module, 1, size, file) != size;
    if (file) fclose(file);
    free(module);
    return bad;
}

int main(int count, char **arguments) {
    static const char *const expected[SHADERS][4] = {
        {"local_size_x = 64", "buffer", "binding = 1"}, {"local_size_x = 64", "if (", "for (;;)"}, {"shared uint", "barrier();", "fma("},
        {"gl_Position", "binding = 2, std140", "layout(location = 1) in", "layout(location = 1) out"},
        {"layout(location = 0) in", "layout(location = 0) out"}, {"texture(tex0", "\n    {\n        discard;\n    }\n", "layout(location = 1) in"},
        {"log2(", "exp2(", "sqrt(", "binding = 2, std140"}, {"local_size_x = 64", "buffer"}, {"local_size_x = 64", "vec4 data[]"},
        {"local_size_x = 64", ".data[min(", "if (("},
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
        bad |= compile(arguments[1], test_shaders[i].name, glsl, test_shaders[i].stage);
        free(glsl);
    }
    /* what a table says is found, though the registers that say where the table is are not in the program's memory */
    uint32_t *const light = test_shader_draw(6);
    for (int turn = 0; turn < 6; ++turn) /* the first ones are looked at twice */
        if (shader_buffer(light, SHADER_PIXEL, 0) != (uintptr_t)memory + TEST_LIGHT) { printf("a tabela de constantes não foi lida (%d)\n", turn); bad = 1; break; }
    /* a sampler that asks for sRGB: the shader computes it only for what the video card does not convert by itself */
    static const struct { const char *name; uint32_t data, number; int computed; } kinds[] = {{"RGBA8", 10, 0, 0}, {"RGBA8 já sRGB", 10, 9, 0}, {"BC1", 35, 0, 0}, {"BC3", 37, 0, 0}, {"5_6_5", 16, 0, 0}, {"R8", 1, 0, 1}, {"BC5", 39, 0, 1}, {"RGBA16 real", 12, 7, 1}};
    for (size_t i = 0; i < sizeof kinds / sizeof *kinds; ++i)
        for (int asked = 0; asked < 2; ++asked) {
            char error[256] = "";
            uint32_t *const r = test_shader_draw(5);
            r[TEST_PIXEL_DATA + 1] = (r[TEST_PIXEL_DATA + 1] & 0xfffff) | kinds[i].data << 20 | kinds[i].number << 26;
            r[TEST_PIXEL_DATA + 8] |= (uint32_t)asked << 20;
            char *glsl = shader_translate(r, SHADER_PIXEL, error, sizeof error);
            const int computed = glsl && (strstr(glsl, "pow(") || strstr(glsl, "exp2("));
            if (!glsl || computed != (asked && kinds[i].computed)) { printf("sRGB pedido na leitura, %s: contas no shader %d, pedido %d %s\n", kinds[i].name, computed, asked, error); bad = 1; }
            free(glsl);
        }
    bad |= rows();
    char messages[128];
    size_t size = 1;
    if (shader_compile("#version 430\nvoid main() { nothing(); }\n", SHADER_PIXEL, &size, messages, sizeof messages) || size || !strstr(messages, "nothing")) {
        printf("o compilador aceitou um shader errado, ou não disse por quê: %s\n", messages);
        bad = 1;
    }
    uint32_t sum = 0;
    for (int i = 0; i < 3 * NUMBERS; ++i) sum = sum * 31 + test_shader_answer(i / NUMBERS, in, i % NUMBERS);
    printf("respostas dos shaders de cálculo: %08x\n", sum);
    return bad;
}
