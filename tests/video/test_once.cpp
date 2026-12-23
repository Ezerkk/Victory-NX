// SPDX-License-Identifier: GPL-2.0-or-later
// The table of what was done in this frame answers as the one of the library
#include <cstdio>
#include <cstdlib>
#include <new>
#include <unordered_map>
#include "once.h"

static unsigned wrong;
static size_t asked;
void* operator new(size_t size) { ++asked; if (void* p = malloc(size)) return p; abort(); }
void operator delete(void* p) noexcept { free(p); }
void operator delete(void* p, size_t) noexcept { free(p); }
static void check(const char* what, bool good) { if (!good) printf("o que já foi feito no quadro: %s\n", what), ++wrong; }

int main() {
    uint64_t seed = 1;
    const auto next = [&] { seed = seed * 6364136223846793005ull + 1442695040888963407ull; return seed >> 20; };
    Video::Once<uint64_t> table(16);
    bool found = true, missing = true, counted = true;
    for (int frame = 0; frame < 300; ++frame) {
        std::unordered_map<uint64_t, uint64_t> same;
        const uint64_t some = next() % (frame % 10 ? 40 : 3000);
        for (uint64_t i = 0; i < some; ++i) {
            /* also keys that want the same place, the 0, and some twice */
            const uint64_t key = i % 3 ? next() % 5000 : (next() % 64) << 40, value = next();
            found &= table.Add(key, value) == value;
            same[key] = value;
        }
        for (const auto& [key, value] : same) { const uint64_t* const v = table.Find(key); found &= v && *v == value; }
        for (int i = 0; i < 200; ++i) { const uint64_t key = next() % 10000; missing &= (table.Find(key) != nullptr) == same.contains(key); }
        counted &= table.Count() == same.size();
        table.Forget();
        for (const auto& [key, value] : same) missing &= !table.Find(key);
    }
    check("falta algo, ou veio outra coisa", found);
    check("achou o que não havia", missing);
    check("a conta", counted);
    const size_t before = asked;
    for (int frame = 0; frame < 100; ++frame) { for (int i = 0; i < 1000; ++i) table.Add(next(), 1); table.Forget(); }
    check("pediu memória", asked == before);
    if (!wrong) puts("o que já foi feito no quadro: igual à tabela da biblioteca, sem pedir memória");
    return wrong != 0;
}
