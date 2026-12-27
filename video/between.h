// SPDX-License-Identifier: GPL-2.0-or-later
// The frames made between two of the program (limitlessNX does them, draw.cpp asks): what of the image is not a part of the
// scene, and when to make one.
//
// Texts and bars stay where they are while what is behind them moves. A frame made between two would bend them, so who makes it
// has to know where they are. The program draws the scene, whose draws look at the depth; it may pass the image on to other
// surfaces, for effects; and then it puts these over the last of them, as strips that mix with what is there and do not look at
// any depth. So that surface is copied before the first of them, and what is different at the end is not of the scene
// (FilterSigns of filter.h).
//
// When the camera goes to another place at once there is nothing between the two frames, and what would be made is one over the
// other. The video card sees that (FilterChange), and then who looks at the screen gets the second one twice (FilterVertexIf).
#pragma once
#include <cstdint>

namespace Video {

struct Signs {
    enum { Least = 8, MostCopies = 3 }; // draws with depth in a scene: menus and films have none; and copies in a frame
    struct Draw { uint64_t surface; bool screen, rectangle, mixes, looks, writes; }; // screen: as large as it; looks, writes: the depth
    uint64_t surface = 0; // the one that was copied
    uint32_t draws = 0, copies = 0;
    bool good = false;    // nothing of the scene came to it after that

    void Start() { *this = {}; }
    bool Scene() const { return draws >= Least; }
    bool Known() const { return copies; }
    /* True: the surface has to be copied before this draw */
    bool Before(const Draw& d) {
        if (!d.screen) return false;
        draws += d.looks && !d.rectangle;
        if (!d.mixes || d.rectangle || d.looks || d.writes) {
            if (surface == d.surface) good = false;
            return false;
        }
        if (!Scene() || (good && surface == d.surface) || copies == MostCopies) return false;
        surface = d.surface;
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
