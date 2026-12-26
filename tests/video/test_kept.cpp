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
    { // the sums are what they always were
        const auto data = some(70000, 9);
        uint64_t all = 0;
        for (uint32_t size = 0; size < 70000; size += size < 300 ? 1 : 977) all = (all ^ Video::Sum(data.data() + size % 7, size > 8 ? size - 8 : size)) * 0x100000001b3;
        check("as somas não são as de antes", all == 0xabd540926d5a43d5);
    }
    for (const uint32_t span : {8u, 100u, 1000u, 1024u, 5000u, 32768u, 100000u, 1u << 20, 3000000u}) {
        const auto data = some(span, 3), other = some(span, 4);
        Video::Glance g;
        g.Take(data.data(), span);
        bool same = true;
        for (int i = 0; i < 100; ++i) same &= g.Same(data.data(), span);
        check("a textura que não muda", same);
        for (int i = 0; i < 40; ++i) { // what someone else looked at before gives the same answers
            uint64_t now[2], then[2];
            Video::Glance other_one = g;
            Video::Glance::Some(data.data(), span, g.Next(), now);
            Video::Glance::Some(other.data(), span, g.Next(), then);
            same &= !other_one.Same(data.data(), span, then) && g.Same(other.data(), span, now);
        }
        check("o que foi olhado antes", same);
        check("outra textura no lugar é vista na hora", !g.Same(other.data(), span));
        const auto looks = [&](uint32_t from, uint32_t size) { // how many until the change is seen, at the worst time to begin
            auto touched = data;
            for (uint32_t i = from; i < std::min(from + size, span); ++i) touched[i] ^= 0x55;
            uint32_t most = 0;
            for (int start = 0; start < 32; ++start) {
                g.Same(data.data(), span);
                Video::Glance now = g;
                uint32_t n = 1;
                while (n < 100 && now.Same(touched.data(), span)) ++n;
                most = std::max(most, n);
            }
            return most;
        };
        for (uint32_t i = 0; i < 8; ++i) {
            const uint32_t at = uint32_t(uint64_t(span) * i / 8) & ~63u, step = std::max(64u, span / 4096 & ~63u);
            const auto piece = [&](uint32_t lines) { return looks(at, std::min(lines * step + 64, span - at)); }; // so many whole ones
            check("uma parte em 64 é vista na hora", looks(at, std::min(std::max(span / 64, 64u) + 64, span - at)) == 1);
            check("uma linha, em 16 quadros", piece(1) <= 16);
            if (span <= 262144) check("e um byte, onde estiver", looks(at + (span - at) / 3, 1) <= 16);
        }
    }
    if (!wrong) puts("pontos guardados: ok");
    return wrong != 0;
}
