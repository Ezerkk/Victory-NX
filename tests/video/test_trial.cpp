// SPDX-License-Identifier: GPL-2.0-or-later
#include "trial.h"
#include <cstdio>

static int run(const uint64_t (&ms)[4], uint64_t* frames) {
    Video::Trial<4> trial;
    for (*frames = 0; trial.best < 0 && *frames < 100000; ++*frames) trial.Took(trial.Way(*frames), ms[trial.Way(*frames)] * 1000 + *frames % 7);
    for (uint64_t i = 0; i < 64; ++i) if (trial.Way(i) != trial.best) return -2; // from then on only that one
    return trial.best;
}
int main() {
    static const struct { uint64_t ms[4]; int best; } cases[] = {{{1000, 900, 800, 850}, 2}, {{1000, 990, 995, 985}, 0}, {{1000, 1200, 1100, 900}, 3}, {{1000, 700, 800, 900}, 1}, {{1000, 1200, 1200, 1200}, 0}};
    int bad = 0;
    for (const auto& c : cases) {
        uint64_t frames;
        const int best = run(c.ms, &frames);
        if (best != c.best || frames != 4 * 320) { printf("escolha %d em %llu quadros, esperada %d\n", best, (unsigned long long)frames, c.best); bad = 1; }
    }
    Video::Trial<2> nothing; // frames without that kind of work do not count
    for (int i = 0; i < 5000; ++i) nothing.Took(nothing.Way(uint64_t(i)), 0);
    if (nothing.best != -1) { printf("escolheu sem medir\n"); bad = 1; }
    printf("escolha do mais rápido: %s\n", bad ? "ERRO" : "ok");
    return bad;
}
