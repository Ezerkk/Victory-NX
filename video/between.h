// SPDX-License-Identifier: GPL-2.0-or-later
// The frames made between two of the program (limitlessNX does them, draw.cpp asks): what of the image is not a part of the
// scene, and when to make one.
//
// Texts and bars stay where they are while what is behind them moves. A frame made between two would bend them, so who makes it
// has to know where they are. The program draws the scene, whose draws look at the depth; then it puts these over it, as strips
// that mix with what is there and do not look at any depth. So the surface is copied before the first of them, and what is
// different at the end is not of the scene (FilterSigns of filter.h).
#pragma once
#include <cstdint>

namespace Video {

struct Signs {
    enum { Least = 8, MostCopies = 3 }; // draws with depth in a scene: menus and films have none; and copies in a frame
    struct Draw { uint64_t surface; bool screen, rectangle, mixes, looks, writes; }; // screen: as large as it; looks, writes: the depth
    uint64_t surface = 0; // of the scene
    uint32_t draws = 0, copies = 0;
    bool good = false;    // nothing of the scene came after the copy

    void Start() { *this = {}; }
    bool Scene() const { return draws >= Least; }
    bool Known() const { return Scene() && copies; }
    /* True: the surface has to be copied before this draw */
    bool Before(const Draw& d) {
        if (!d.screen) return false;
        if (d.looks && !d.rectangle) {
            if (surface != d.surface) *this = {}, surface = d.surface;
            ++draws;
        }
        if (surface != d.surface) return false;
        if (!d.mixes || d.rectangle || d.looks || d.writes) { good = false; return false; }
        if (good || !Scene() || copies == MostCopies) return false;
        good = true;
        ++copies;
        return true;
    }
};

/* When: with the program between 20 and 40 frames in a second. It is not worth it for who has 60, and with less than that what
 * moves is too far away */
struct Pace {
    enum What { Rest, Learn, Make }; // Learn: this frame is the first of a pair, or came too late to put another before it
    static constexpr uint64_t Ms = 1000000, Usual = 33 * Ms, Pause = 200 * Ms;
    uint64_t usual = Usual;
    bool out = false, last = false;

    What Frame(uint64_t length, bool scene) { // ns since the one before
        if (length < Pause) usual = (usual * 7 + length) / 8;
        else last = false;
        out = usual < (out ? 25 : 22) * Ms || usual > (out ? 45 : 52) * Ms;
        if (!scene || out) { last = false; return Rest; }
        const bool pair = last && length < usual * 2;
        last = true;
        return pair ? Make : Learn;
    }
};

} // namespace Video
