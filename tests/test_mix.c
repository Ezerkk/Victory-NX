/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "../boot/mix.h"
#include "check.h"
#include <math.h>

static bool near(float a, float b) { return fabsf(a - b) < 1e-5f; }
int main(void) {
    float stereo[2 * 4800];
    static const int16_t one[2] = {16384, -32768}, two[4] = {16384, 0, -16384, 8192};
    CHECK(near(mix_down(stereo, one, 0, 2), 1) && near(stereo[0], .5f) && near(stereo[1], .5f) && near(stereo[2], -1) && near(stereo[3], -1));
    CHECK(near(mix_down(stereo, two, 1, 2), .5f) && near(stereo[0], .5f) && !stereo[1] && near(stereo[2], -.5f) && near(stereo[3], .25f));
    /* Each of the 8 channels alone: where it is heard, and how much */
    static const float parts[8][2] = {{1, 0}, {0, 1}, {.7f, .7f}, {0, 0}, {.5f, 0}, {0, .5f}, {.5f, 0}, {0, .5f}};
    for (int k = 0; k < 8; ++k) {
        float eight[8] = {0};
        int16_t whole[8] = {0};
        eight[k] = .5f;
        whole[k] = 16384;
        mix_down(stereo, eight, 5, 1);
        CHECK(near(stereo[0], parts[k][0] / 2) && near(stereo[1], parts[k][1] / 2));
        mix_down(stereo, whole, 6, 1);
        CHECK(near(stereo[0], parts[k][0] / 2) && near(stereo[1], parts[k][1] / 2));
    }
    static const float bad[4] = {NAN, .5f, INFINITY, 0};
    CHECK(mix_down(stereo, bad, 4, 2) == 0 && !stereo[0] && !stereo[1] && !stereo[2] && !stereo[3]);
    CHECK(mix_channels(3) == 1 && mix_channels(4) == 2 && mix_channels(7) == 8);

    /* Low sounds stay as they are. A loud one is lowered whole, with both sides in the same proportion, and what comes
     * after goes back to what it was. */
    static int16_t out[2 * 4800];
    float limiter = 1;
    static const float quiet[4] = {.5f, -.25f, 1, -1};
    mix_finish(out, quiet, 2, &limiter);
    CHECK(limiter == 1 && out[0] == 16383 && out[1] == -8191 && out[2] == 32767 && out[3] == -32767);
    static const float loud[2] = {4, -2};
    mix_finish(out, loud, 1, &limiter);
    CHECK(near(limiter, .25f) && out[0] == 32767 && out[1] == -16383);
    for (int i = 0; i < 2 * 4800; ++i) stereo[i] = .5f;
    mix_finish(out, stereo, 4800, &limiter);
    CHECK(out[0] > 4000 && out[0] < 4200 && out[2 * 4799] > 8500 && out[2 * 4799] < 16383); /* a tenth of a second later */
    for (int i = 1; i < 4800; ++i) CHECK(out[2 * i] >= out[2 * i - 2]);
    for (int i = 0; i < 20; ++i) mix_finish(out, stereo, 4800, &limiter);
    CHECK(out[0] >= 16370); /* the last bit of a float does not let it go further */
    puts("test_mix: ok");
    return 0;
}
