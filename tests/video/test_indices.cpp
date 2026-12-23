// SPDX-License-Identifier: GPL-2.0-or-later
// video/indices.h against looking at them one by one
#include "indices.h"
#include <cstdio>
#include <cstdlib>
#include <vector>

template <typename T> static bool check(int turn) {
    std::vector<T> all(size_t(rand()) % 70 + 1);
    const uint32_t from = uint32_t(rand()) % 8 % uint32_t(all.size()), count = uint32_t(all.size()) - from; // also where 16 bytes do not start
    for (T& i : all) i = rand() % 4 ? T(uint32_t(rand()) * 40503u) : rand() % 2 ? T(~T(0)) : T(rand() % 9);
    for (const bool cut : {false, true}) {
        uint32_t wanted = 0;
        for (uint32_t i = from; i < all.size(); ++i) if (!cut || all[i] != T(~T(0))) wanted = std::max<uint32_t>(wanted, all[i]);
        const uint32_t got = Video::Highest(all.data() + from, count, cut);
        if (got != wanted) { printf("índices: volta %d, %zu bytes, %u índices: %u, esperado %u\n", turn, sizeof(T), count, got, wanted); return false; }
    }
    return true;
}
int main() {
    srand(1);
    for (int turn = 0; turn < 20000; ++turn) if (!check<uint16_t>(turn) || !check<uint32_t>(turn)) return 1;
    puts("maior índice: ok");
    return 0;
}
