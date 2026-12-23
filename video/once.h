// SPDX-License-Identifier: GPL-2.0-or-later
// What was already done in this frame, by a key that is a hash. Thousands of these are noted in each frame and all of them
// are forgotten at its end: here that is one number that changes, and no memory is asked for or given back.
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace Video {
template <typename V> class Once {
    struct Cell { uint64_t key, turn; V value; };
public:
    explicit Once(size_t least = 4096) : cells(least) {} // a power of two
    /* What is there, or nothing. Good until the next Add */
    V* Find(uint64_t key) {
        for (size_t at = Place(key);; at = (at + 1) & (cells.size() - 1)) {
            Cell& c = cells[at];
            if (c.turn != turn) return nullptr;
            if (c.key == key) return &c.value;
        }
    }
    V& Add(uint64_t key, V value) { // instead of the one with the same key, if there is one
        if (V* const there = Find(key)) return *there = value;
        if (2 * (count + 1) > cells.size()) {
            std::vector<Cell> old(2 * cells.size());
            old.swap(cells);
            for (const Cell& c : old) if (c.turn == turn) Free(c.key) = c;
        }
        ++count;
        Cell& c = Free(key);
        c = {key, turn, value};
        return c.value;
    }
    void Forget() { ++turn; count = 0; }
    size_t Count() const { return count; }

private:
    size_t Place(uint64_t key) const { return (key ^ key >> 32) & (cells.size() - 1); }
    Cell& Free(uint64_t key) {
        size_t at = Place(key);
        while (cells[at].turn == turn) at = (at + 1) & (cells.size() - 1);
        return cells[at];
    }
    std::vector<Cell> cells;
    uint64_t turn = 1; // of the cells that count: a new one has 0
    size_t count = 0;
};
} // namespace Video
