// SPDX-License-Identifier: GPL-2.0-or-later
// Which of a few ways of doing the same work takes less: each one in turns, and from then on the best
#pragma once
#include <cstdint>

namespace Video {

template <int Ways> struct Trial {
    enum { Turn = 16, Enough = 320 }; // frames
    int best = -1;                    // -1: still trying
    uint64_t time[Ways] = {}, frames[Ways] = {};

    int Way(uint64_t frame) const { return best >= 0 ? best : int(frame / Turn % Ways); }
    void Took(int way, uint64_t ns) { // way: the one that this frame was made in
        if (best >= 0 || !ns) return;
        time[way] += ns;
        ++frames[way];
        for (const uint64_t n : frames) if (n < Enough) return;
        const auto mean = [&](int w) { return double(time[w]) / double(frames[w]); };
        int least = 1;
        for (int w = 2; w < Ways; ++w) if (mean(w) < mean(least)) least = w;
        best = mean(least) < .98 * mean(0) ? least : 0; // the first one is the simple one: the others have to be worth it
    }
};

} // namespace Video
