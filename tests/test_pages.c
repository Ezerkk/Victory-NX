/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "../boot/pages.h"
#include <stdio.h>
#include <stdlib.h>

enum { PAGES = 64 * 5 };
int main(void) {
    static uint64_t bits[PAGES / 64];
    static bool plain[PAGES];
    unsigned answers[2] = {0};
    srand(1);
    for (int turn = 0; turn < 4000; ++turn) {
        const uint64_t first = (uint64_t)rand() % PAGES, last = first + (uint64_t)rand() % (PAGES - first + 1);
        const bool used = rand() & 1;
        for (uint64_t i = first; i < last; ++i) {
            if (pages_set(bits, i, used) != (plain[i] != used)) { puts("pages: a mudança não foi contada certo"); return 1; }
            plain[i] = used;
        }
        for (int look = 0; look < 50; ++look) {
            const uint64_t from = (uint64_t)rand() % PAGES, to = from + (uint64_t)rand() % ((look & 1 ? PAGES - from : 9 < PAGES - from ? 9 : PAGES - from) + 1);
            const bool state = rand() & 1;
            bool want = true;
            for (uint64_t i = from; i < to; ++i) want &= plain[i] == state;
            if (pages_are(bits, from, to, state) != want) { printf("pages: de %d a %d errado\n", (int)from, (int)to); return 1; }
            ++answers[want];
        }
    }
    if (answers[0] < 1000 || answers[1] < 1000) { puts("pages: o teste não testa"); return 1; }
    puts("pages: ok");
    return 0;
}
