/* SPDX-License-Identifier: GPL-2.0-or-later
 * The position that the corner shader of shaders.s gives, found without running it */
#include <stdio.h>
#include <string.h>
#include "test_shaders.h"

int main(void) {
    static _Alignas(256) uint8_t memory[TEST_MEMORY];
    const uint32_t *in;
    uint32_t *out;
    test_shaders_start(memory, &in, &out);
    static const float inputs[32][4] = {{7, 3, 50, 60}, {70, 80, 90, 100}}, constants[4] = {2, -4, .5f, 100};
    const float wanted[4] = {2 * 7 + .5f, -4 * 3 + 100, .5f, 1}; /* the first two constants * the corner + the next two */
    float place[4] = {0};
    const int good = shader_position(test_shader_draw(4), inputs[0], constants, place);
    if (!good || memcmp(place, wanted, sizeof wanted)) {
        printf("posição: %d: %g %g %g %g\n", good, (double)place[0], (double)place[1], (double)place[2], (double)place[3]);
        return 1;
    }
    puts("posição: ok");
}
