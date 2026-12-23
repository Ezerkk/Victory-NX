// SPDX-License-Identifier: GPL-2.0-or-later
// Which draws only put one depth everywhere, and so can be a clear. In doubt, none
#include <cmath>
#include <cstdio>
#include "fill.h"

using Video::Corner;
static unsigned wrong;
static void check(const char* what, bool good) { if (!good) printf("limpeza: %s\n", what), ++wrong; }
int main() {
    const float w = 4096, h = 2048;
    const auto fills = [&](Corner a, Corner b, Corner c, Corner d) { const Corner all[4] = {a, b, c, d}; return Video::Fills(all, 0, 0, w, h); };
    check("a superfície inteira", fills({0, 0, 1}, {w, 0, 1}, {w, h, 1}, {0, h, 1}));
    check("ao contrário, com zero", fills({0, h, 0}, {w, h, 0}, {w, 0, 0}, {0, 0, 0}));
    check("maior que ela", fills({-5, -5, 1}, {-5, h + 9, 1}, {w + 1, h + 9, 1}, {w + 1, -5, 1}));
    check("falta uma coluna", !fills({1, 0, 1}, {w, 0, 1}, {w, h, 1}, {1, h, 1}));
    check("falta uma linha", !fills({0, 0, 1}, {w, 0, 1}, {w, h - 1, 1}, {0, h - 1, 1}));
    check("meio ponto fora", !fills({0, 0, 1}, {w - .5f, 0, 1}, {w - .5f, h, 1}, {0, h, 1}));
    check("cruzado", !fills({0, 0, 1}, {w, 0, 1}, {0, h, 1}, {w, h, 1}));
    check("inclinado", !fills({-w, 0, 1}, {w / 2, -h, 1}, {2 * w, h, 1}, {w / 2, 3 * h, 1}));
    check("torto num canto", !fills({0, 0, 1}, {w, 0, 1}, {w + 1, h, 1}, {0, h, 1}));
    check("um canto mais fundo", !fills({0, 0, 1}, {w, 0, 1}, {w, h, 0}, {0, h, 1}));
    check("outra profundidade", !fills({0, 0, .5f}, {w, 0, .5f}, {w, h, .5f}, {0, h, .5f}));
    check("nada", !fills({0, 0, 1}, {0, 0, 1}, {0, 0, 1}, {0, 0, 1}));
    check("sem número", !fills({NAN, 0, 1}, {w, 0, 1}, {w, h, 1}, {NAN, h, 1}) && !fills({0, 0, NAN}, {w, 0, NAN}, {w, h, NAN}, {0, h, NAN}));
    const Corner corners[4] = {{0, 0, 1}, {w, 0, 1}, {w, h, 1}, {0, h, 1}};
    for (int missing = 0; missing < 4; ++missing) // three corners of a rectangle, whichever they are
        for (int turn = 0; turn < 3; ++turn) {
            const Corner three[3] = {corners[(missing + 1 + turn) % 4 == missing ? (missing + 1) % 4 : (missing + 1 + turn) % 4], corners[(missing + 1 + (turn + 1) % 3) % 4], corners[(missing + 1 + (turn + 2) % 3) % 4]};
            Corner all[4];
            check("três cantos", Video::Fourth(three, all) && Video::Fills(all, 0, 0, w, h));
        }
    const Corner bent[3] = {{0, 0, 1}, {w, 1, 1}, {w, h, 1}};
    Corner all[4];
    check("três cantos sem ângulo reto", !Video::Fourth(bent, all));
    if (!wrong) puts("limpeza: ok");
    return wrong != 0;
}
