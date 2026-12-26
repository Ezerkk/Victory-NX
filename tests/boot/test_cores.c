/* SPDX-License-Identifier: GPL-2.0-or-later
 * boot/switch/cores.h: who gets a core, and who may not take it. */
#include "../check.h"
#include "../../boot/switch/cores.h"
#include <stdio.h>
#include <stdlib.h>

int main(void) {
    enum { MAIN, VIDEO, CARD, LOOKS, SOUND, FILES, JOB, HELPER, COUNT };
    Share t[COUNT] = {[MAIN] = {.busy = 80, .usual = 0x3b}, [VIDEO] = {.busy = 74, .usual = 0x3b}, [CARD] = {.busy = 70, .usual = 0x3b},
                      [LOOKS] = {.busy = 16, .usual = 0x3b}, [SOUND] = {.busy = 14, .usual = 0x38}, [FILES] = {.busy = 60, .usual = 0x39}, [JOB] = {.busy = 2, .usual = 0x3b},
                      [HELPER] = {.busy = 3, .usual = 0x39, .helper = true}};
    share_cores(t, COUNT, 100, 0xf); /* a fight */
    CHECK(t[MAIN].cores == 1 && t[VIDEO].cores == 2 && t[CARD].cores == 4);
    CHECK(t[SOUND].cores == 8 && t[FILES].cores == 8); /* before them in line, so out of their cores, however much they work */
    CHECK(t[LOOKS].cores == 0xf && t[JOB].cores == 0xf); /* only while the owners sleep */
    CHECK(t[MAIN].now == 0x3a && t[CARD].now == 0x3a && t[LOOKS].now == 0x3b && t[SOUND].now == 0x38 && t[FILES].now == 0x39);
    CHECK(t[HELPER].cores == 6 && t[HELPER].now == 0x39); /* ahead of the owners, but for the first thread */
    t[MAIN].busy = 60, t[VIDEO].busy = 25, t[CARD].busy = 90; /* another order: nobody changes place */
    share_cores(t, COUNT, 100, 0xf);
    CHECK(t[MAIN].cores == 1 && t[VIDEO].cores == 2 && t[CARD].cores == 4);
    t[VIDEO].busy = 1, t[LOOKS].busy = 50; /* one stops, and another one takes its core */
    share_cores(t, COUNT, 100, 0xf);
    CHECK(t[VIDEO].cores == 0xf && t[VIDEO].now == 0x3b && !t[VIDEO].own && t[LOOKS].cores == 2 && t[LOOKS].own);
    t[JOB].busy = 40; /* a fourth one: ahead of the rest, in the core that is left */
    share_cores(t, COUNT, 100, 0xf);
    CHECK(!t[JOB].own && t[JOB].cores == 8 && t[JOB].now == 0x3a);
    t[HELPER].busy = 30; /* it works too much to pass ahead */
    share_cores(t, COUNT, 100, 0xf);
    CHECK(!t[HELPER].own && t[HELPER].cores == 0xf && t[HELPER].now == 0x3b);
    for (int i = 0; i < COUNT; ++i) t[i].busy = 0;
    share_cores(t, COUNT, 100, 0xf); /* everyone sleeps */
    for (int i = 0; i < COUNT; ++i) CHECK(t[i].cores == 0xf && !t[i].own);
    t[MAIN].busy = t[VIDEO].busy = 90;
    share_cores(t, COUNT, 100, 0xb); /* other cores allowed */
    CHECK(t[MAIN].cores == 1 && t[VIDEO].cores == 2 && t[SOUND].cores == 8);
    for (int i = 0; i < COUNT; ++i) t[i] = (Share){.busy = 90, .usual = 0x3b};
    share_cores(t, COUNT, 100, 1); /* with a single one there is nothing to share */
    for (int i = 0; i < COUNT; ++i) CHECK(t[i].cores == 1 && !t[i].own);
    for (int turn = 0; turn < 100000; ++turn) { /* whatever happens: everyone has where to run, and no core has two owners */
        const uint32_t allowed = turn % 7 ? 0xf : (uint32_t)rand() % 15 + 1;
        for (int i = 0; i < COUNT; ++i) t[i].busy = (uint64_t)rand() % 101, t[i].usual = i == SOUND ? 0x38 : i == FILES || i == HELPER ? 0x39 : 0x3b, t[i].helper = i == HELPER;
        share_cores(t, COUNT, 100, allowed);
        uint32_t taken = 0;
        for (int i = 0; i < COUNT; ++i) if (t[i].own) { CHECK(__builtin_popcount(t[i].cores) == 1 && !(taken & t[i].cores)); taken |= t[i].cores; }
        for (int i = 0; i < COUNT; ++i) CHECK(t[i].cores && !(t[i].cores & ~allowed) && (t[i].own || i == HELPER || t[i].now == 0x3b || !(t[i].cores & taken)));
        CHECK(!t[MAIN].own || t[HELPER].now == 0x3b || !(t[HELPER].cores & t[MAIN].cores) || !(taken & ~t[MAIN].cores));
    }
    printf("nucleos: divididos como se espera\n");
    return 0;
}
