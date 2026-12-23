// SPDX-License-Identifier: GPL-2.0-or-later
// The highest of the indices of a draw, 16 bytes at a time: it says how many corners the draw may use.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>

namespace Video {
/* cut: the index with all the bits starts another strip, and is not a corner */
template <typename T> uint32_t Highest(const T* index, uint32_t count, bool cut) {
    typedef T Part __attribute__((vector_size(16)));
    constexpr uint32_t Each = 16 / sizeof(T);
    constexpr T End = T(~T(0));
    Part most = {}, end;
    for (uint32_t i = 0; i < Each; ++i) end[i] = End;
    uint32_t i = 0;
    for (; i + Each <= count; i += Each) {
        Part some;
        memcpy(&some, index + i, sizeof some);
        if (cut) some = some & (Part)(some != end);
        most = some > most ? some : most;
    }
    uint32_t result = 0;
    for (uint32_t k = 0; k < Each; ++k) result = std::max<uint32_t>(result, most[k]);
    for (; i < count; ++i) if (!cut || index[i] != End) result = std::max<uint32_t>(result, index[i]);
    return result;
}
} // namespace Video
