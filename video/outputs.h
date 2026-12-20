// SPDX-License-Identifier: GPL-2.0-or-later
// Pieces of the program's memory whose newest content is somewhere else, because the video card computed it. They never
// overlap: the last one wins. T has a `size`, in bytes.
#pragma once
#include <cstdint>
#include <iterator>
#include <map>

namespace Video {
template <typename T> struct Outputs {
    std::map<uint64_t, T> all; // by where each one starts

    /* The one with all of [address, address + size), which may end up to `slack` bytes later: buffers of corners whose first
     * field is not the first of the structure seem to end after the last corner */
    typename std::map<uint64_t, T>::iterator With(uint64_t address, uint64_t size, uint64_t slack) {
        auto it = all.upper_bound(address);
        if (it == all.begin()) return all.end();
        --it;
        return address - it->first < it->second.size && address - it->first + size <= it->second.size + slack ? it : all.end();
    }
    /* Each one with something there: use(start, it), which may take it out of the map */
    template <typename F> void Over(uint64_t address, uint64_t size, F use) {
        auto it = all.upper_bound(address);
        if (it != all.begin() && std::prev(it)->first + std::prev(it)->second.size > address) --it;
        while (it != all.end() && it->first < address + size) {
            const auto now = it++;
            use(now);
        }
    }
};
} // namespace Video
