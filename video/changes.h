/* SPDX-License-Identifier: GPL-2.0-or-later
 * Places of the program's memory that who writes there says are new, each time: the pictures of a film. */
#pragma once
#include <atomic>
#include <cstdint>
#include <mutex>
namespace Video {
class Changes {
    static constexpr uint32_t Places = 32;
    struct Place { std::atomic<uint64_t> start{}, end{}; std::atomic<uint32_t> times{}; } places[Places];
    std::mutex telling;
    uint32_t next = 0, all = 0;
public:
    void Tell(uint64_t address, uint64_t size) {
        std::lock_guard lock(telling);
        const uint32_t time = ++all;
        for (auto& p : places)
            if (p.start == address && p.end == address + size) { p.times = time; return; }
        Place& p = places[next++ % Places];
        p.end = 0; // no one finds it in between
        p.start = address;
        p.times = time;
        p.end = address + size;
    }
    uint32_t Of(uint64_t address) const { // another number after each time, 0 where no one said anything
        uint32_t newest = 0;
        for (const auto& p : places)
            if (address >= p.start && address < p.end && p.times > newest) newest = p.times;
        return newest;
    }
};
}
