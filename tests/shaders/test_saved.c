/* SPDX-License-Identifier: GPL-2.0-or-later
 * A translation that was kept in the card says the same as the one just made, of each shader of shaders.s */
#include <stdio.h>
#include "test_shaders.h"

int main(void) {
    static _Alignas(256) uint8_t memory[TEST_MEMORY];
    const uint32_t *in;
    uint32_t *out;
    test_shaders_start(memory, &in, &out);
    size_t total = 0;
    int bad = 0;
    for (int i = 0; i < SHADERS; ++i) {
        const int stage = test_shaders[i].stage;
        const uint32_t *registers = stage == SHADER_COMPUTE ? test_shader_dispatch(i, 0, TEST_LARGE, GROUP) : test_shader_draw(stage == SHADER_VERTEX ? 4 : i);
        const size_t size = shader_saved(registers, stage);
        if (!size) printf("tradução guardada: %s não voltou igual\n", test_shaders[i].name), bad = 1;
        total += size;
    }
    if (!bad) printf("tradução guardada: ok, %zu bytes por shader\n", total / SHADERS);
    return bad;
}
