// SPDX-License-Identifier: GPL-2.0-or-later
// Most of what a game draws stays the same in its memory for minutes, and the video card may keep a copy instead of a new
// one for each frame. The game does not say when it writes there, so who uses the copy has to look. All of it at first;
// what has been the same for long, by parts: a few in each frame, so that all is seen in eight.
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

namespace Video {
/* The change of any one word changes it: all that is done to each word can be undone */
inline uint64_t Sum(const uint8_t* data, size_t size) {
    typedef uint32_t Four __attribute__((vector_size(16)));
    struct Sixteen { Four v[4]; } sum = {}, next;
    const auto add = [&] { for (int i = 0; i < 4; ++i) sum.v[i] = sum.v[i] * 0x9e3779b1u + next.v[i]; };
    const size_t whole = size & ~size_t(63);
    for (size_t at = 0; at < whole; at += 64) {
        memcpy(&next, data + at, 64);
        add();
    }
    if (whole < size) {
        next = {};
        memcpy(&next, data + whole, size - whole);
        add();
    }
    uint64_t one = size;
    for (int i = 0; i < 16; ++i) one = (one ^ sum.v[i / 4][i % 4]) * 0x100000001b3 ^ one >> 47;
    return one;
}

/* Has this of the memory been the same for long enough? */
class Steady {
public:
    static constexpr uint32_t Part = 4096;
    /* Once in each frame that uses it, or more. True: it has, and it still is what it was in the last time with that answer */
    bool Look(const uint8_t* data, uint32_t size, uint64_t frame) {
        if ((state == Changes || state == Watched) && frame < next) return false;
        if (state == Changes) state = Unknown, times = Times - 1; // one more chance
        const uint32_t count = (size + Part - 1) / Part;
        if (state == Unknown) sums.assign(count, 0);
        const auto differs = [&](uint32_t i) {
            const uint64_t now = Sum(data + i * Part, std::min(Part, size - i * Part));
            return std::exchange(sums[i], now) != now;
        };
        if (state == Kept) {
            const uint64_t age = frame - since;
            const uint32_t turns = frame > used + 8 || age < 30 ? 1 : age < 120 ? 2 : age < 480 ? 4 : 8, some = (count + turns - 1) / turns;
            used = frame;
            bool same = true;
            for (uint32_t i = 0; i < Words; ++i) same &= words[i] == Word(data, size, i);
            for (uint32_t i = 0; i < some && same; ++i) {
                same = !differs(cursor);
                cursor = (cursor + 1) % count;
            }
            if (same) return true;
            /* Another thing is in its place, or it is one that changes a little at a time. The second would be seen late again */
            uint32_t others = 0;
            for (uint32_t i = 0; i < count; ++i) others += differs(i);
            Again(others + 1 < count && count > 1, frame);
            return false;
        }
        uint32_t others = 0;
        for (uint32_t i = 0; i < count; ++i) others += differs(i);
        if (state == Unknown) { state = Watched; next = frame + 1; return false; }
        if (others) { Again(false, frame); return false; }
        if (++equal < 5) { next = frame + (1u << equal); return false; }
        for (uint32_t i = 0; i < Words; ++i) words[i] = Word(data, size, i);
        state = Kept;
        since = used = frame;
        cursor = 0;
        return true;
    }

private:
    enum State : uint8_t { Unknown, Watched, Kept, Changes } state = Unknown;
    static constexpr uint32_t Words = 8, Times = 3, Rest = 600; // so many changes, and nobody looks for a while
    static uint32_t Word(const uint8_t* data, uint32_t size, uint32_t i) {
        uint32_t word;
        memcpy(&word, data + (uint64_t(size - 4) * i / (Words - 1) & ~uint64_t(3)), 4);
        return word;
    }
    void Again(bool never, uint64_t frame) {
        state = never || ++times >= Times ? Changes : Watched;
        equal = 0;
        next = never ? ~0ull : frame + (state == Changes ? Rest : 1);
        if (state == Changes) std::vector<uint64_t>().swap(sums);
    }
    uint8_t equal = 0, times = 0;
    uint32_t cursor = 0;
    uint64_t next = 0, since = 0, used = 0;
    std::array<uint32_t, Words> words{};
    std::vector<uint64_t> sums;
};
} // namespace Video
