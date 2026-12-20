// SPDX-License-Identifier: GPL-2.0-or-later
// Against the slow way: who wrote each byte last
#include "outputs.h"
#include <cstdio>
#include <cstdlib>
#include <vector>

struct Piece { uint64_t size; int id; };
int main() {
    constexpr uint64_t Base = 1ull << 36, Bytes = 512;
    Video::Outputs<Piece> outputs;
    std::vector<int> owner(Bytes, 0);
    srand(1);
    const auto bad = [](const char* what, int turn) { printf("saídas: %s (%d)\n", what, turn); return 1; };
    unsigned found = 0, partial = 0;
    for (int turn = 1; turn < 20000; ++turn) {
        const uint64_t at = uint64_t(rand()) % (Bytes - 64), size = uint64_t(rand()) % 64 + 1;
        if (rand() % 3 == 0) { // a new one takes the place of what it touches
            outputs.Over(Base + at, size, [&](auto it) {
                for (int& o : owner) if (o == it->second.id) o = 0;
                outputs.all.erase(it);
            });
            outputs.all[Base + at] = {size, turn};
            for (uint64_t i = 0; i < size; ++i) owner[at + i] = turn;
            continue;
        }
        bool whole = owner[at] != 0;
        for (uint64_t i = 0; i < size; ++i) whole &= owner[at + i] == owner[at];
        const auto it = outputs.With(Base + at, size, 0);
        if ((it != outputs.all.end()) != whole || (whole && it->second.id != owner[at])) return bad("a errada, ou nenhuma", turn);
        found += whole;
        std::vector<int> seen(Bytes, 0);
        outputs.Over(Base + at, size, [&](auto piece) {
            for (uint64_t i = 0; i < piece->second.size; ++i) seen[piece->first - Base + i] = piece->second.id;
        });
        for (uint64_t i = 0; i < size; ++i) if (seen[at + i] != owner[at + i]) return bad("faltou um pedaço", turn);
        partial += !whole && !outputs.all.empty();
    }
    outputs.all.clear();
    outputs.all[Base] = {100, 1};
    if (outputs.With(Base + 12, 100, 16) == outputs.all.end()) return bad("a folga do fim não vale", 0);
    if (outputs.With(Base + 12, 105, 16) != outputs.all.end() || outputs.With(Base + 100, 4, 16) != outputs.all.end()) return bad("folga demais", 0);
    if (outputs.With(Base - 4, 8, 16) != outputs.all.end()) return bad("começa antes", 0);
    if (!found || !partial) return bad("casos que faltaram", 0);
    puts("saídas dos cálculos: ok");
    return 0;
}
