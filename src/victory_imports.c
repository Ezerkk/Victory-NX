/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "victory_imports.h"
#include <string.h>

static const VictoryImport *const tables[] = {victory_event_flag_imports, victory_offline_imports};
enum { TABLES = sizeof tables / sizeof *tables };

static const VictoryImport *find(const char *id) {
    if (id)
        for (int t = 0; t < TABLES; ++t)
            for (const VictoryImport *i = tables[t]; i->id; ++i)
                if (!strcmp(i->id, id)) return i;
    return NULL;
}

uintptr_t victory_resolve(const char *nid_lib) {
    const VictoryImport *i = find(nid_lib);
    return i ? (uintptr_t)i->function : 0;
}

const char *victory_import_name(const char *nid_lib) {
    const VictoryImport *i = find(nid_lib);
    return i ? i->name : NULL;
}

size_t victory_import_count(void) {
    size_t n = 0;
    for (int t = 0; t < TABLES; ++t)
        for (const VictoryImport *i = tables[t]; i->id; ++i) ++n;
    return n;
}
