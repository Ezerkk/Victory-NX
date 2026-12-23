// SPDX-License-Identifier: GPL-2.0-or-later
// Games clear a depth with the draw of a rectangle. The video card has a faster way, which gives the same when the
// rectangle covers all there is to draw on and has the same depth, one of the two ends, in all of it.
#pragma once
#include <algorithm>

namespace Video {
struct Corner { float x, y, z; }; // in pixels, and the depth
/* The corners go around it. A pixel is drawn when its middle is inside */
inline bool Fills(const Corner (&c)[4], float left, float top, float right, float bottom) {
    if (c[0].z != 0 && c[0].z != 1) return false;
    for (int i = 0; i < 4; ++i) {
        const Corner &a = c[i], &b = c[(i + 1) % 4], &across = c[(i + 2) % 4];
        if (a.z != c[0].z || (a.x == b.x) == (a.y == b.y) || a.x == across.x || a.y == across.y) return false;
    }
    const auto [x0, x1] = std::minmax({c[0].x, c[1].x, c[2].x, c[3].x});
    const auto [y0, y1] = std::minmax({c[0].y, c[1].y, c[2].y, c[3].y});
    return x0 <= left + .25f && x1 >= right - .25f && y0 <= top + .25f && y1 >= bottom - .25f;
}
/* A rectangle is asked with three corners. False: they have no right angle along the sides */
inline bool Fourth(const Corner (&three)[3], Corner (&all)[4]) {
    for (int i = 0; i < 3; ++i) {
        const Corner &middle = three[i], &a = three[(i + 1) % 3], &b = three[(i + 2) % 3];
        const bool one = middle.x == a.x && middle.y == b.y, other = middle.y == a.y && middle.x == b.x;
        if (one == other) continue;
        all[0] = a;
        all[1] = middle;
        all[2] = b;
        all[3] = {one ? b.x : a.x, one ? a.y : b.y, middle.z};
        return true;
    }
    return false;
}
} // namespace Video
