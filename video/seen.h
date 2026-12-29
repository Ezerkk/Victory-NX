// SPDX-License-Identifier: GPL-2.0-or-later
// Which texture is a button of the PS4's controller, by what is drawn in it: a dark body with the shape of the button and, over it, a
// symbol or its name. What is looked for is described here by formulas, as buttons.h does with the ones of the Switch, so nothing of the
// program is needed to know them. What is only similar stays as it is: both the body and what is over it have to be the same.
#pragma once
#include "buttons.h"

namespace Video {
namespace Seen {
using Ink::P;
struct Part { char sign; float x, y, wide, high, thick; }; // its middle, and half of its sides, to the middle of the lines, and of them
/* How far outside of the lines of it, in pixels */
inline float Sign(const Part& a, P p) {
    const auto path = [&](std::initializer_list<P> points) {
        float d = 1e9f;
        const auto at = [&](P q) { return P{a.x + q.x * a.wide, a.y + q.y * a.high}; };
        for (const P* q = points.begin(); q + 1 != points.end(); ++q) d = std::min(d, Ink::Line(p, at(q[0]), at(q[1])));
        return d - a.thick;
    };
    switch (a.sign) {
    case 'x': return std::min(path({{-1, -1}, {1, 1}}), path({{1, -1}, {-1, 1}}));
    case 'o': return std::fabs(std::hypot(p.x - a.x, p.y - a.y) - a.wide) - a.thick;
    case 's': return path({{-1, -1}, {1, -1}, {1, 1}, {-1, 1}, {-1, -1}});
    case 't': return path({{0, -1}, {1, 1}, {-1, 1}, {0, -1}});
    case '1': return path({{-.9f, -.8f}, {.5f, -.9f}, {.5f, 1}});
    case '2': return path({{-1, -.5f}, {-.8f, -.85f}, {-.3f, -1}, {.4f, -1}, {.9f, -.75f}, {.9f, -.3f}, {-1, 1}, {1, 1}});
    case '3': return path({{-1, -.6f}, {-.6f, -1}, {.4f, -1}, {.9f, -.7f}, {.9f, -.3f}, {.4f, 0}, {-.2f, 0}, {.4f, 0}, {1, .3f}, {1, .7f}, {.5f, 1}, {-.6f, 1}, {-1, .6f}});
    case 'L': return path({{-1, -1}, {-1, 1}, {1, 1}});
    case 'R': return path({{-1, 1}, {-1, -1}, {.4f, -1}, {.95f, -.7f}, {.95f, -.25f}, {.4f, .05f}, {-1, .05f}, {.2f, .05f}, {1, 1}});
    case 'O': return path({{-1, -.5f}, {-.4f, -1}, {.4f, -1}, {1, -.5f}, {1, .5f}, {.4f, 1}, {-.4f, 1}, {-1, .5f}, {-1, -.5f}});
    case 'P': return path({{-1, 1}, {-1, -1}, {.4f, -1}, {1, -.7f}, {1, -.2f}, {.4f, .05f}, {-1, .05f}});
    case 'T': return std::min(path({{-1, -1}, {1, -1}}), path({{0, -1}, {0, 1}}));
    case 'I': return path({{0, -1}, {0, 1}});
    case 'N': return path({{-1, 1}, {-1, -1}, {1, 1}, {1, -1}});
    case 'S': return path({{1, -.6f}, {.5f, -1}, {-.5f, -1}, {-1, -.6f}, {-.8f, -.2f}, {.8f, .2f}, {1, .6f}, {.5f, 1}, {-.5f, 1}, {-1, .6f}});
    default: return 1e9f;
    }
}
enum class Body { Disc, Shoulder, Trigger, Pressed, Named };
struct Shape { Button button; Body body; float radius; Part parts[7]; };
constexpr Shape Shapes[] = {
    {Button::B, Body::Disc, 25.8f, {{'x', 32.3f, 31.8f, 9.5f, 9.5f, 3.6f}}},
    {Button::A, Body::Disc, 25.8f, {{'o', 32, 32, 11.4f, 11.4f, 2.9f}}},
    {Button::Y, Body::Disc, 25.8f, {{'s', 32, 31.5f, 10.6f, 10.8f, 2.7f}}},
    {Button::X, Body::Disc, 25.8f, {{'t', 32, 30, 11.5f, 10.3f, 2.7f}}},
    {Button::L, Body::Shoulder, 0, {{'L', 24, 31, 4.5f, 9.5f, 2.8f}, {'1', 43.5f, 31, 3, 9.5f, 2.8f}}},
    {Button::R, Body::Shoulder, 0, {{'R', 23.5f, 31, 4.5f, 9.5f, 2.8f}, {'1', 43.5f, 31, 3, 9.5f, 2.8f}}},
    {Button::ZL, Body::Trigger, 0, {{'L', 22, 37, 4.5f, 9.5f, 2.8f}, {'2', 41.5f, 36.5f, 5, 10, 2.7f}}},
    {Button::ZR, Body::Trigger, 0, {{'R', 21.3f, 37, 4.3f, 9.5f, 2.8f}, {'2', 41.5f, 36.5f, 5, 10, 2.7f}}},
    {Button::StickR, Body::Pressed, 26, {{'R', 22, 32, 5, 9.5f, 2.7f}, {'3', 41.3f, 32, 5.3f, 9.5f, 2.7f}}},
    {Button::StickRSmall, Body::Disc, 20.8f, {{'R', 26, 33.5f, 4, 6.8f, 2.2f}, {'3', 40.5f, 33.5f, 4.3f, 6.8f, 2.2f}}},
    {Button::Plus, Body::Named, 0, {{'O', 20, 15, 4.6f, 7.4f, 2.4f}, {'P', 35.6f, 15, 3.5f, 7, 2.4f}, {'T', 51.3f, 15, 4.5f, 7, 2.3f}, {'I', 64, 15, 0, 7, 2.3f},
                                    {'O', 77, 15, 4.6f, 7.4f, 2.4f}, {'N', 93.8f, 15, 4.6f, 7, 2.4f}, {'S', 110, 15, 4.5f, 7.4f, 2.4f}}},
};
constexpr float NameBelow = 28; // the name of Body::Named goes over the button, and not inside of it
inline float Outside(const Shape& s, P p) {
    switch (s.body) {
    case Body::Shoulder: return Ink::Shoulder(p, 32, 8.5f, 55);
    case Body::Trigger: return Ink::Trigger(p, 32, 60);
    case Body::Pressed: return std::min(std::hypot(p.x - 32.3f, p.y - 32.5f) - s.radius, Ink::Arrow(p, 32.3f));
    case Body::Named: return std::hypot(p.x - 63.5f, std::max(std::fabs(p.y - 44) - 5, 0.f)) - 11.5f;
    default: return std::hypot(p.x - 32.3f, p.y - 32) - s.radius;
    }
}
/* From 0 to 1: how much of the body is there and nothing else, how much of what is bright is of the lines, and how much of the lines is bright */
struct Score { float body = 0, bright = 0, lines = 0; };
/* What a shape wants of each pixel. Made once, because the formulas take long */
enum : uint8_t { Inside = 1, Solid = 2, Clear = 4, Named = 8, Looked = 16, Near = 32, Line = 64 };
struct Wanted { const Shape* shape; uint32_t width; bool letters; std::vector<uint8_t> pixels; };
inline Wanted Want(const Shape& s) {
    Wanted w{&s, s.body == Body::Named ? 128u : 64u, s.parts[1].sign != 0, {}};
    const float top = w.letters && s.body != Body::Named ? s.parts[0].y - s.parts[0].high - s.parts[0].thick - 2 : 0; // a body may shine above its name
    for (uint32_t y = 0; y < 64; ++y)
        for (uint32_t x = 0; x < w.width; ++x) {
            const P p = {float(x) + .5f, float(y) + .5f};
            const float out = Outside(s, p);
            float line = 1e9f;
            for (const Part& a : s.parts) line = std::min(line, Sign(a, p));
            uint8_t is = 0;
            if (s.body == Body::Named && p.y < NameBelow) is = Named | Looked;
            else {
                is = uint8_t((out < 0 ? Inside : 0) | (out < -1.5f ? Solid : 0) | (out > 1.5f ? Clear : 0));
                if (out < -4 && p.y > top && !(s.body == Body::Pressed && Ink::Arrow(p, 32.3f) < 2)) is |= Looked; // the edge may shine too
            }
            if (is & Looked) is |= uint8_t((line < .9f ? Near : 0) | (line < -1 ? Line : 0));
            w.pixels.push_back(is);
        }
    return w;
}
inline const std::vector<Wanted>& All() {
    static const std::vector<Wanted> all = [] { std::vector<Wanted> v; for (const Shape& s : Shapes) v.push_back(Want(s)); return v; }();
    return all;
}
/* The pixels, as many as the shape has: R, G, B and A, with the first three in any order */
inline Score Compare(const Wanted& w, const uint8_t* c) {
    uint32_t area = 0, wrong = 0, bright = 0, near = 0, lines = 0, there = 0;
    for (const uint8_t is : w.pixels) {
        const bool solid = c[3] > 127;
        area += is & Inside, wrong += (is & Solid && !solid) || (is & Clear && solid);
        if (is & Looked && (solid || !(is & Named))) {
            const bool on = (w.letters ? std::min({c[0], c[1], c[2]}) : std::max({c[0], c[1], c[2]})) > 115; // letters are white, and symbols have a color
            bright += on, near += on && is & Near, lines += (is & Line) != 0, there += on && is & Line;
        } else lines += (is & Line) != 0;
        c += 4;
    }
    return {1 - float(wrong) / float(area), bright ? float(near) / float(bright) : 0, float(there) / float(lines)};
}
/* What all three have to be. The buttons of the program have 0.91 or more, and the others of its images 0.73 or less */
constexpr float Enough = .88f;
/* What is wrong in the body counts twice: a disc and the same with an arrow are 0.91 of each other */
inline float Least(const Score& s, bool alone = true) { return std::min({alone ? 2 * s.body - 1 : 1, s.bright, s.lines}); }
} // namespace Seen

/* The one of the Switch that goes in the place of this image, or None */
inline Button SeenButton(const uint8_t* pixels, uint32_t width, uint32_t height) {
    Button button = Button::None;
    float best = Seen::Enough;
    if (height != 64) return button;
    for (const auto& w : Seen::All())
        if (w.width == width)
            if (const float s = Seen::Least(Seen::Compare(w, pixels)); s > best) best = s, button = w.shape->button;
    return button;
}
/* A ring that has the four symbols where RingButtons draws */
inline bool SeenRing(const uint8_t* pixels, uint32_t width, uint32_t height) {
    if (width != 256 || height != 256) return false;
    std::vector<uint8_t> one(64 * 64 * 4);
    for (const auto& at : RingPlaces) {
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 64; ++x) {
                constexpr float Scale = RingRadius / 25.5f;
                const int from_x = std::clamp(int(at.x + (float(x) + .5f - 32) * Scale), 0, 255), from_y = std::clamp(int(at.y + (float(y) + .5f - 32) * Scale), 0, 255);
                memcpy(&one[size_t(y * 64 + x) * 4], pixels + size_t(from_y * 256 + from_x) * 4, 4);
            }
        const auto& all = Seen::All();
        const auto w = std::find_if(all.begin(), all.end(), [&](const auto& one) { return one.shape->button == at.button; });
        if (Seen::Least(Seen::Compare(*w, one.data()), false) < Seen::Enough) return false; // what is around it is of the ring
    }
    return true;
}
/* The same for the data of a texture, in BC3 or 8_8_8_8. Button::Ring: RingButtons is for it */
inline Button SeenIn(const std::vector<uint8_t>& data, uint32_t width, uint32_t height, bool bc3) {
    const bool ring = bc3 && width == 256 && height == 256;
    if (!(ring || (height == 64 && (width == 64 || width == 128))) || data.size() != size_t(width) * height * (bc3 ? 1 : 4)) return Button::None;
    if (!bc3) return SeenButton(data.data(), width, height);
    std::vector<uint8_t> pixels(size_t(width) * height * 4);
    for (uint32_t n = 0; n < data.size() / 16; ++n) {
        uint8_t block[64];
        FromBc3(data.data() + 16 * size_t(n), block);
        for (uint32_t row = 0; row < 4; ++row) memcpy(&pixels[(size_t(n / (width / 4) * 4 + row) * width + n % (width / 4) * 4) * 4], block + 16 * row, 16);
    }
    return !ring ? SeenButton(pixels.data(), width, height) : SeenRing(pixels.data(), width, height) ? Button::Ring : Button::None;
}
} // namespace Video
