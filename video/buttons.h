// SPDX-License-Identifier: GPL-2.0-or-later
// The program shows the buttons of the PS4's controller, each one in a texture of its own. In the place of these go the ones of the
// Switch that are in the same place of the controller, as the program gets them (boot/switch/host.c). They are drawn here, by
// formulas, and nothing of the program's files changes. A texture is known by the hash of what it has.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace Video {

enum class Button { None, A, B, X, Y, L, R, ZL, ZR, StickR, StickRSmall, Plus };
struct ButtonTexture { uint64_t name; Button button; };
/* Those of 8_8_8_8 have blue first; the others are BC3 */
constexpr ButtonTexture ButtonTextures[] = {
    {0x0000000000000000, Button::B},  {0x0000000000000000, Button::A},  {0x0000000000000000, Button::Y},      {0x0000000000000000, Button::X},
    {0x0000000000000000, Button::ZL}, {0x0000000000000000, Button::ZR}, {0x0000000000000000, Button::R},      {0x0000000000000000, Button::StickR},
    {0x0000000000000000, Button::Plus},
    {0x0000000000000000, Button::B},  {0x0000000000000000, Button::L},  {0x0000000000000000, Button::R},      {0x0000000000000000, Button::StickRSmall},
    {0x0000000000000000, Button::ZL},
};
constexpr uint64_t ButtonRing = 0x0000000000000000; // of the quiz, 256x256 in BC3: the four of the right side around a clock, in the same image
inline Button ButtonOf(uint64_t name) {
    for (const auto& t : ButtonTextures) if (t.name == name) return t.button;
    return Button::None;
}

namespace Ink { // distances, in pixels; y goes down
struct P { float x, y; };
inline float Line(P p, P a, P b) {
    const float dx = b.x - a.x, dy = b.y - a.y, along = std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / (dx * dx + dy * dy), 0.f, 1.f);
    return std::hypot(p.x - a.x - along * dx, p.y - a.y - along * dy);
}
inline float Bowl(P p, P center, float r) { // the right half of a circle
    if (p.x >= center.x) return std::fabs(std::hypot(p.x - center.x, p.y - center.y) - r);
    return std::min(std::hypot(p.x - center.x, p.y - center.y - r), std::hypot(p.x - center.x, p.y - center.y + r));
}
/* From the middle of the lines of a letter, whose sides are at -1 and 1 up and down */
inline float Letter(char letter, P p) {
    const auto path = [&](std::initializer_list<P> points) {
        float d = 1e9f;
        for (const P* a = points.begin(); a + 1 != points.end(); ++a) d = std::min(d, Line(p, a[0], a[1]));
        return d;
    };
    switch (letter) {
    case 'A': return std::min(path({{-.72f, 1}, {0, -1}, {.72f, 1}}), path({{-.45f, .4f}, {.45f, .4f}}));
    case 'B': return std::min({path({{.1f, -1}, {-.55f, -1}, {-.55f, 1}, {.1f, 1}}), path({{-.55f, -.04f}, {.1f, -.04f}}), Bowl(p, {.1f, -.52f}, .48f), Bowl(p, {.1f, .48f}, .52f)});
    case 'X': return std::min(path({{-.65f, -1}, {.65f, 1}}), path({{.65f, -1}, {-.65f, 1}}));
    case 'Y': return std::min(path({{-.68f, -1}, {0, .08f}, {.68f, -1}}), path({{0, .08f}, {0, 1}}));
    case 'L': return path({{-.5f, -1}, {-.5f, 1}, {.55f, 1}});
    case 'R': return std::min({path({{.08f, -1}, {-.55f, -1}, {-.55f, 1}}), path({{-.55f, .1f}, {.08f, .1f}, {.6f, 1}}), Bowl(p, {.08f, -.45f}, .55f)});
    case 'Z': return path({{-.55f, -1}, {.55f, -1}, {-.55f, 1}, {.55f, 1}});
    default: return std::min(path({{-1, 0}, {1, 0}}), path({{0, -1}, {0, 1}})); // +
    }
}
} // namespace Ink

/* At one place of a texture of width x 64: R, G, B from 0 to 255, and A from 0 to 1 */
struct Dot { float color[3], alpha; };
inline Dot ButtonDot(Button button, float width, Ink::P p) {
    using Ink::P;
    enum { Disc, Shoulder, Trigger } shape = Disc;
    P middle = {width / 2, 32};
    float radius = 25.5f, half = 11.5f, thick = 3.3f, top = 6.5f, bottom = 57.5f; // half: of the letter, up and down
    const char* text = "+";
    bool stick = false, arrow = false;
    switch (button) {
    case Button::A: text = "A"; break;
    case Button::B: text = "B"; break;
    case Button::X: text = "X"; break;
    case Button::Y: text = "Y"; break;
    case Button::L: case Button::R: shape = Shoulder, text = button == Button::L ? "L" : "R", middle.y = 30.5f, half = 10.5f, top = 8.5f, bottom = 55; break;
    case Button::ZL: case Button::ZR: shape = Trigger, text = button == Button::ZL ? "ZL" : "ZR", middle.y = 36, half = 10, thick = 2.9f, top = 2.5f, bottom = 60; break;
    case Button::StickR: text = "R", stick = arrow = true, middle.y = 33, half = 8.5f, thick = 3, top = 7.5f, bottom = 58.5f; break;
    case Button::StickRSmall: text = "R", stick = true, radius = 21, half = 8, thick = 2.8f, top = 11, bottom = 53; break;
    default: half = 11; break;
    }
    const float letter_y = arrow ? 36.5f : middle.y;
    const float across = std::fabs(p.x - middle.x), round = std::hypot(p.x - middle.x, p.y - middle.y);
    float body; // how far outside
    if (shape == Disc) body = round - radius;
    else if (shape == Shoulder) { // flat above, and with large corners below
        const float corner = p.y > 32 ? 20 : 2, dx = across - 29 + corner, dy = std::fabs(p.y - (top + bottom) / 2) - (bottom - top) / 2 + corner;
        body = std::hypot(std::max(dx, 0.f), std::max(dy, 0.f)) + std::min(std::max(dx, dy), 0.f) - corner;
    } else { // round above, and wider below
        const float wide = 18.5f + std::max(p.y - 21, 0.f) * .19f, dx = across - wide + 4, dy = p.y - bottom + 4;
        body = p.y < 21 ? std::hypot(p.x - middle.x, p.y - 21) - 18.5f : std::hypot(std::max(dx, 0.f), std::max(dy, 0.f)) + std::min(std::max(dx, dy), 0.f) - 4;
    }
    const auto cover = [](float d) { return std::clamp(.5f - d, 0.f, 1.f); };
    const float down = std::clamp((p.y - top) / (bottom - top), 0.f, 1.f);
    float color[3], shade = 84 - 60 * down;
    if (body > -2.5f) shade = 100 - 42 * down;                           // the edge
    if (stick && round < radius - 5) shade = 24 + 50 * down;             // the hollow of the top of a stick
    for (float& c : color) c = shade;
    float alpha = cover(body);
    const auto over = [&](float amount, float r, float g, float b) {
        const float from[3] = {r, g, b};
        for (int i = 0; i < 3; ++i) color[i] += (from[i] - color[i]) * amount;
        alpha += (1 - alpha) * amount;
    };
    if (arrow) { // pressed: over the edge, pointing at the stick
        const float in = std::max(3 - p.y, (across - 19 + (p.y - 3) * 1.25f) * .625f);
        over(cover(in), 120, 100, 0);
        over(cover(in + 1.3f), 255, 236, 40);
    }
    float ink = 1e9f;
    const int count = int(strlen(text));
    for (int i = 0; i < count; ++i) {
        const float at = middle.x + (count == 1 ? 0 : i ? 9.6f : -9.6f);
        ink = std::min(ink, Ink::Letter(text[i], {(p.x - at) / half, (p.y - letter_y) / half}) * half);
    }
    over(cover(ink - thick - 1.6f), 10, 10, 10);
    over(cover(ink - thick), 250, 250, 250);
    return {{color[0], color[1], color[2]}, alpha};
}
/* width x height pixels, R, G, B and A */
inline std::vector<uint8_t> DrawButton(Button button, uint32_t width, uint32_t height) {
    std::vector<uint8_t> out;
    out.reserve(size_t(width) * height * 4);
    for (uint32_t y = 0; y < height; ++y)
        for (uint32_t x = 0; x < width; ++x) {
            const Dot dot = ButtonDot(button, float(width), {float(x) + .5f, float(y) + .5f});
            for (const float c : dot.color) out.push_back(uint8_t(c + .5f));
            out.push_back(uint8_t(dot.alpha * 255 + .5f));
        }
    return out;
}
/* Blocks of 4x4. The sides are multiples of 4 */
inline std::vector<uint8_t> ToBc3(const std::vector<uint8_t>& pixels, uint32_t width, uint32_t height) {
    std::vector<uint8_t> out;
    out.reserve(pixels.size() / 4);
    for (uint32_t y = 0; y < height; y += 4)
        for (uint32_t x = 0; x < width; x += 4) {
            const uint8_t* at[16];
            for (uint32_t i = 0; i < 16; ++i) at[i] = pixels.data() + (size_t(y + i / 4) * width + x + i % 4) * 4;
            const auto light = [](const uint8_t* p) { return p[0] * 2 + p[1] * 5 + p[2]; };
            const auto [dark, bright] = std::minmax_element(at, at + 16, [&](const uint8_t* a, const uint8_t* b) { return light(a) < light(b); });
            const auto [least, most] = std::minmax_element(at, at + 16, [](const uint8_t* a, const uint8_t* b) { return a[3] < b[3]; });
            const int a0 = (*most)[3], a1 = (*least)[3];
            uint8_t block[16] = {uint8_t(a0), uint8_t(a1)};
            uint64_t alphas = 0;
            uint32_t colors = 0;
            uint16_t ends[2];
            int palette[4][3];
            for (int e = 0; e < 2; ++e) {
                const uint8_t* const p = e ? *dark : *bright;
                const int r = (p[0] * 31 + 127) / 255, g = (p[1] * 63 + 127) / 255, b = (p[2] * 31 + 127) / 255;
                ends[e] = uint16_t(r << 11 | g << 5 | b);
                palette[e][0] = r << 3 | r >> 2, palette[e][1] = g << 2 | g >> 4, palette[e][2] = b << 3 | b >> 2;
            }
            for (int c = 0; c < 3; ++c) palette[2][c] = (2 * palette[0][c] + palette[1][c]) / 3, palette[3][c] = (palette[0][c] + 2 * palette[1][c]) / 3;
            for (int i = 0; i < 16; ++i) {
                uint32_t best = 0, choice = 0;
                if (a0 > a1) {
                    const int step = ((at[i][3] - a1) * 7 + (a0 - a1) / 2) / (a0 - a1); // 7: a0
                    choice = step == 7 ? 0 : step == 0 ? 1 : uint32_t(8 - step);
                }
                alphas |= uint64_t(choice) << 3 * i;
                int nearest = 1 << 30;
                for (uint32_t c = 0; c < 4; ++c) {
                    int far = 0;
                    for (int k = 0; k < 3; ++k) far += (at[i][k] - palette[c][k]) * (at[i][k] - palette[c][k]);
                    if (far < nearest) nearest = far, best = c;
                }
                colors |= best << 2 * i;
            }
            for (int i = 0; i < 6; ++i) block[2 + i] = uint8_t(alphas >> 8 * i);
            memcpy(block + 8, ends, 4);
            memcpy(block + 12, &colors, 4);
            out.insert(out.end(), block, block + 16);
        }
    return out;
}
inline void FromBc3(const uint8_t* b, uint8_t (&out)[64]) { // one block: 16 pixels
    int alpha[8] = {b[0], b[1]}, color[4][3];
    for (int i = 2; i < 8; ++i) alpha[i] = b[0] > b[1] ? ((8 - i) * b[0] + (i - 1) * b[1]) / 7 : i < 6 ? ((6 - i) * b[0] + (i - 1) * b[1]) / 5 : i == 6 ? 0 : 255;
    for (int e = 0; e < 2; ++e) {
        const int c = b[8 + 2 * e] | b[9 + 2 * e] << 8;
        color[e][0] = (c >> 11) * 255 / 31, color[e][1] = (c >> 5 & 63) * 255 / 63, color[e][2] = (c & 31) * 255 / 31;
    }
    for (int k = 0; k < 3; ++k) color[2][k] = (2 * color[0][k] + color[1][k]) / 3, color[3][k] = (color[0][k] + 2 * color[1][k]) / 3;
    uint64_t bits = 0;
    memcpy(&bits, b + 2, 6);
    for (int i = 0; i < 16; ++i) {
        for (int k = 0; k < 3; ++k) out[4 * i + k] = uint8_t(color[b[12 + i / 4] >> 2 * (i % 4) & 3][k]);
        out[4 * i + 3] = uint8_t(alpha[bits >> 3 * i & 7]);
    }
}
/* Over the four of ButtonRing. The blocks that have nothing of them stay as they are */
inline void RingButtons(std::vector<uint8_t>& blocks) {
    constexpr uint32_t Side = 256;
    if (blocks.size() != Side * Side) return;
    constexpr float Radius = 23.2f;
    constexpr struct { Button button; float x, y; } places[] = {{Button::X, 128, 41}, {Button::Y, 40, 127}, {Button::A, 216, 127}, {Button::B, 128, 215}};
    for (uint32_t y = 0; y < Side; y += 4)
        for (uint32_t x = 0; x < Side; x += 4)
            for (const auto& at : places) {
                if (std::hypot(float(x) + 2 - at.x, float(y) + 2 - at.y) > Radius + 4) continue;
                uint8_t* const block = blocks.data() + (size_t(y / 4) * (Side / 4) + x / 4) * 16;
                uint8_t pixels[64];
                FromBc3(block, pixels);
                for (uint32_t i = 0; i < 16; ++i) {
                    constexpr float Scale = 25.5f / Radius;
                    const Dot dot = ButtonDot(at.button, 64, {(float(x + i % 4) + .5f - at.x) * Scale + 32, (float(y + i / 4) + .5f - at.y) * Scale + 32});
                    uint8_t* const p = pixels + 4 * i;
                    const float below = float(p[3]) / 255 * (1 - dot.alpha), alpha = dot.alpha + below;
                    if (alpha > 0) for (int k = 0; k < 3; ++k) p[k] = uint8_t((dot.color[k] * dot.alpha + float(p[k]) * below) / alpha + .5f);
                    p[3] = uint8_t(alpha * 255 + .5f);
                }
                memcpy(block, ToBc3({pixels, pixels + 64}, 4, 4).data(), 16);
            }
}
/* In the format that the texture has: BC3, or 8_8_8_8 with blue first */
inline std::vector<uint8_t> ButtonData(Button button, uint32_t width, uint32_t height, bool bc3) {
    std::vector<uint8_t> pixels = DrawButton(button, width, height);
    if (bc3) return ToBc3(pixels, width, height);
    for (size_t i = 0; i < pixels.size(); i += 4) std::swap(pixels[i], pixels[i + 2]);
    return pixels;
}

} // namespace Video
