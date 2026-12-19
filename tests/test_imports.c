/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "check.h"
#include "../src/victory_imports.h"
#include <string.h>

static const struct { const char *id, *name; } missing[] = {
#define X(id, name) {id, name},
#include "missing_imports.inc"
#undef X
};

int main(void) {
    size_t n = sizeof missing / sizeof *missing;
    CHECK_EQ(n, 47); CHECK_EQ(victory_import_count(), n);
    for (size_t i = 0; i < n; ++i) {
        if (!victory_resolve(missing[i].id)) { printf("sem solucao: %s\n", missing[i].name); return 1; }
        const char *name = victory_import_name(missing[i].id);
        CHECK(name && !strcmp(name, missing[i].name));
    }
    CHECK_EQ(victory_resolve(NULL), 0); CHECK_EQ(victory_resolve(""), 0);
    CHECK_EQ(victory_resolve("JTvBflhYazQ"), 0);               /* no library */
    CHECK_EQ(victory_resolve("JTvBflhYazQ#libSceRtc"), 0);     /* wrong library */
    CHECK_EQ(victory_resolve("AAAAAAAAAAA#libkernel"), 0);
    CHECK(victory_import_name("AAAAAAAAAAA#libkernel") == NULL);
    puts("imports: ok"); return 0;
}
