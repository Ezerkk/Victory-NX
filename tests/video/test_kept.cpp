// SPDX-License-Identifier: GPL-2.0-or-later
// What stays the same in the program's memory is found, and any change of it is seen in time
#include <cstdio>
#include "kept.h"

static unsigned wrong;
static void check(const char* what, bool good) { if (!good) printf("pontos guardados: %s\n", what), ++wrong; }
static std::vector<uint8_t> some(uint32_t size, uint32_t seed) {
    std::vector<uint8_t> data(size);
    for (auto& byte : data) byte = uint8_t((seed = seed * 1103515245 + 12345) >> 16);
    return data;
}
/* Looks at it in each frame from there on. Gives the first one with that answer, or 0 */
static uint64_t until(Video::Steady& s, const std::vector<uint8_t>& data, bool answer, uint64_t from, uint64_t frames) {
    for (uint64_t f = from; f < from + frames; ++f) if (s.Look(data.data(), uint32_t(data.size()), f) == answer) return f;
    return 0;
}
int main() {
    for (const uint32_t size : {4u, 60u, 64u, 68u, 500u, 4096u}) {
        auto data = some(size + 4, size);
        const uint64_t sum = Video::Sum(data.data(), size);
        auto moved = data;
        moved.insert(moved.begin(), 4, 0);
        check("a mesma soma em outro lugar", Video::Sum(moved.data() + 4, size) == sum);
        bool all = true;
        for (uint32_t bit = 0; bit < size * 8; ++bit) {
            data[bit / 8] ^= 1 << bit % 8;
            all &= Video::Sum(data.data(), size) != sum;
            data[bit / 8] ^= 1 << bit % 8;
        }
        check("cada bit muda a soma", all);
    }
    for (const uint32_t size : {1024u, 4096u, 5000u, 300000u}) {
        const auto first = some(size, 1), second = some(size, 2);
        Video::Steady s;
        const uint64_t good = until(s, first, true, 1, 100);
        check("o que não muda é guardado, mas não logo", good >= 10 && good <= 60);
        check("e continua guardado", !until(s, first, false, good + 1, 2000));
        check("outro conteúdo é visto na hora", !s.Look(second.data(), size, good + 2001));
        const uint64_t again = until(s, second, true, good + 2002, 100);
        check("e guardado outra vez", again >= good + 2010);

        auto touched = second; // one byte, at the worst place for who only looks at some
        touched[size / 2 + 333] ^= 1;
        check("o que ainda é novo é conferido inteiro", !s.Look(touched.data(), size, again + 1));

        Video::Steady old;
        const uint64_t kept = until(old, first, true, 1, 100);
        check("antigo", !until(old, first, false, kept + 1, 2000));
        touched = first;
        touched[size / 2 + 333] ^= 1;
        const uint64_t seen = until(old, touched, false, kept + 2001, 100);
        check("um byte que muda é visto", seen && seen <= kept + 2001 + (size <= 4096 ? 0 : 8));
        check("e quem muda só em parte não é mais guardado", size <= 4096 || !until(old, touched, true, seen + 1, 2000));

        Video::Steady away; // not used for a while: all of it is looked at
        const uint64_t there = until(away, first, true, 1, 100);
        check("ausente", !until(away, first, false, there + 1, 2000));
        check("o que mudou enquanto ninguém usava é visto na hora", !away.Look(touched.data(), size, there + 2100));
    }
    Video::Steady busy;
    bool never = true;
    for (uint64_t f = 1; f < 3000; ++f) never &= !busy.Look(some(2000, uint32_t(f / 3)).data(), 2000, f); // the same for three frames
    check("o que muda sempre nunca é guardado", never);
    if (!wrong) puts("pontos guardados: ok");
    return wrong != 0;
}
