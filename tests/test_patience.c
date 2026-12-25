/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "../switch/patience.h"
#include <stdio.h>
#include <stdlib.h>

static unsigned limit, last, calls;
static int ask(unsigned seconds) {
    ++calls;
    if (!seconds || seconds > limit) return 0;
    last = seconds;
    return 1;
}
int main(void) {
    static const unsigned limits[] = {0, 1, 2, 9, 10, 15, 30, 60, 299, 300, 3600, 86399, 86400, 100000};
    for (size_t i = 0; i < sizeof limits / sizeof *limits; ++i) {
        limit = limits[i], last = calls = 0;
        const unsigned found = patience_find(ask, 86400), want = limit > 86400 ? 86400 : limit;
        if (found != want || last != want || calls > 18) {
            printf("patience: limite %u: achou %u, ficou %u, em %u pedidos\n", limit, found, last, calls);
            return 1;
        }
    }
    puts("patience: ok");
    return 0;
}
