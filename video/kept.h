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
class Adding {
    typedef uint32_t Four __attribute__((vector_size(16)));
    Four a = {}, b = {}, c = {}, d = {}; // each by its name: GCC 16 keeps an array of them in the stack
public:
    void Add(const uint8_t* line) {
        Four next;
        memcpy(&next, line, 16), a = a * 0x9e3779b1u + next;
        memcpy(&next, line + 16, 16), b = b * 0x9e3779b1u + next;
        memcpy(&next, line + 32, 16), c = c * 0x9e3779b1u + next;
        memcpy(&next, line + 48, 16), d = d * 0x9e3779b1u + next;
    }
    void Add(const uint8_t* line, size_t size) { // less than 64 bytes
        uint8_t rest[64] = {};
        memcpy(rest, line, size);
        Add(rest);
    }
    uint64_t Sum(uint64_t one) const {
        const Four all[4] = {a, b, c, d};
        for (int i = 0; i < 16; ++i) one = (one ^ all[i / 4][i % 4]) * 0x100000001b3 ^ one >> 47;
        return one;
    }
};
inline uint64_t Sum(const uint8_t* data, size_t size) {
    Adding all;
    const size_t whole = size & ~size_t(63);
    for (size_t at = 0; at < whole; at += 64) {
        __builtin_prefetch(data + at + 384); // past the end too: the part after this one is the next to be looked at
        all.Add(data + at);
    }
    if (whole < size) all.Add(data + whole, size - whole);
    return all.Sum(size);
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

/* For the textures, that are many and large: 4096 lines of each, or all of it if there are not as many, 128 or more in each
 * look. A line is 64 bytes: what takes long is to get it, not to look at all of it. They are other ones each time, all of
 * them in 32 looks, and those of a few looks in a row are far from each other. */
class Glance {
public:
    void Take(const uint8_t* data, uint64_t span) {
        for (uint32_t i = 0; i < Turns(span); ++i) sums[i] = Some(data, span, i);
    }
    bool Same(const uint8_t* data, uint64_t span) {
        turn = (turn + 1) % Turns(span);
        return Some(data, span, turn) == sums[turn];
    }

private:
    static constexpr uint32_t Lines = 4096, Least = 128, Most = Lines / Least;
    static uint64_t Step(uint64_t span) { return std::max<uint64_t>(64, span / Lines & ~63ull); }
    static uint32_t Turns(uint64_t span) {
        uint32_t turns = 1;
        while (turns < Most && span / Step(span) >= uint64_t(2 * turns) * Least) turns *= 2;
        return turns;
    }
    static uint64_t Some(const uint8_t* data, uint64_t span, uint32_t which) {
        const uint32_t turns = Turns(span);
        const uint64_t step = Step(span), next = step * turns;
        Adding all;
        for (uint64_t at = which * (turns > 8 ? 7 : 3) % turns * step; at < span; at += next)
            if (span - at >= 64) all.Add(data + at);
            else all.Add(data + at, span - at);
        return all.Sum(span);
    }
    std::array<uint64_t, Most> sums{};
    uint32_t turn = 0;
};
} // namespace Video
