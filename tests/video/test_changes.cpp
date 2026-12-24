// SPDX-License-Identifier: GPL-2.0-or-later
// Who draws knows of each new picture of a film, at any place inside it, and of nothing else
#include <cstdio>
#include "changes.h"

static unsigned wrong;
static void check(const char* what, bool good) { if (!good) printf("quadros novos: %s\n", what), ++wrong; }
int main() {
    static Video::Changes changes;
    check("nada foi dito", !changes.Of(0) && !changes.Of(0x1000));
    changes.Tell(0x1000, 0x300);
    const uint32_t first = changes.Of(0x1000);
    check("o começo", first), check("as cores", changes.Of(0x1200) == first), check("o fim", !changes.Of(0x1300)), check("antes", !changes.Of(0xfff));
    changes.Tell(0x2000, 0x300);
    check("outro lugar", changes.Of(0x1000) == first && changes.Of(0x2000) && changes.Of(0x2000) != first);
    changes.Tell(0x1000, 0x300);
    check("de novo", changes.Of(0x1000) != first);
    for (uint64_t i = 0; i < 1000; ++i) { // more places than it keeps: the newest ones are there
        const uint64_t at = 0x10000 + i * 0x1000;
        const uint32_t before = changes.Of(at);
        changes.Tell(at, 0x1000);
        check("muitos lugares", changes.Of(at) != before && changes.Of(at + 0xfff) == changes.Of(at));
    }
    if (!wrong) puts("quadros novos: ok");
    return wrong != 0;
}
