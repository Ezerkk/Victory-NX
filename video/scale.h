// SPDX-License-Identifier: GPL-2.0-or-later
// Drawing with more pixels than the program asks for. It goes on as if its screen had 1280x720, so its texts and menus stay as
// they were made: only the images behind its surfaces are larger, and who draws makes the places larger with them. The ones
// that are not a part of the screen (shadows, small pictures) stay as they are. What a program reads of them goes by
// coordinates from 0 to 1, which do not change; only the place of the pixel, which a few shaders look at, has to be the one of
// the program.
#pragma once
#include <cstdint>
#include <string>

namespace Video {
constexpr uint32_t Same = 2; // the scale is in halves: 2 for 720 lines, 3 for 1080, 4 for 1440
inline uint32_t Larger(uint32_t side, uint32_t halves) { return (side * halves + Same - 1) / Same; }
/* The screen, or a half, a quarter... of it, with what completes the tiles of the PS4 */
inline bool OfTheScreen(uint32_t width, uint32_t height) {
    for (uint32_t part = 1; part <= 16; part *= 2) {
        const uint32_t w = 1280 / part, h = 720 / part;
        if (width >= w && width < w + 128 && height >= h && height < h + 64) return true;
    }
    return false;
}
/* The shader sees the place that the pixel would have. Inside uint() it is which one of four neighbours the pixel is
 * (emit_spirv_warp.cpp of shadPS4), and stays the real one */
inline std::string AsAsked(std::string glsl, uint32_t halves) {
    static const std::string name = "gl_FragCoord.";
    const std::string factor = " * " + std::string(halves == 3 ? "0.666666687" : halves == 4 ? "0.5" : "1.0") + ")";
    for (size_t at = 0; halves != Same && (at = glsl.find(name, at)) != std::string::npos;) {
        const size_t end = at + name.size() + 1;
        const char part = end <= glsl.size() ? glsl[end - 1] : 0;
        const bool alone = end >= glsl.size() || !(glsl[end] == '_' || (glsl[end] >= 'a' && glsl[end] <= 'z')); // and not .xy
        const bool neighbour = at >= 5 && !glsl.compare(at - 5, 5, "uint(");
        if ((part != 'x' && part != 'y') || !alone || neighbour) { at = end; continue; }
        glsl.insert(end, factor);
        glsl.insert(at, "(");
        at = end + factor.size() + 1;
    }
    return glsl;
}
} // namespace Video
