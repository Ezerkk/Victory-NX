// SPDX-License-Identifier: GPL-2.0-or-later
// Which surfaces are drawn larger, how much, and what the shaders see of it
#include <cstdio>
#include "scale.h"

static unsigned wrong;
static void check(const char* what, bool good) { if (!good) printf("tamanho: %s\n", what), ++wrong; }
int main() {
    using namespace Video;
    for (const auto& s : {std::pair{1280, 720}, {1280, 768}, {640, 360}, {640, 384}, {320, 180}, {384, 192}, {160, 90}, {80, 45}, {128, 64}})
        check("parte da tela", OfTheScreen(uint32_t(s.first), uint32_t(s.second)));
    for (const auto& s : {std::pair{4096, 4096}, {2048, 2048}, {1024, 1024}, {512, 512}, {256, 256}, {128, 128}, {64, 64}, {16, 16}, {1920, 1080}, {1024, 512}, {2048, 1024}, {1, 1}, {1280, 1280}})
        check("outra coisa", !OfTheScreen(uint32_t(s.first), uint32_t(s.second)));
    check("720", Larger(1280, 2) == 1280 && Larger(45, 2) == 45);
    check("1080", Larger(1280, 3) == 1920 && Larger(720, 3) == 1080 && Larger(768, 3) == 1152 && Larger(45, 3) == 68);
    check("1440", Larger(1280, 4) == 2560 && Larger(720, 4) == 1440 && Larger(45, 4) == 90);
    const std::string all = "a = gl_FragCoord.x * b; c = vec2(gl_FragCoord.y, gl_FragCoord.x); d = gl_FragCoord.z; e = gl_FragCoord.w; f = gl_FragCoord.y";
    check("em 720 nada muda", AsAsked(all, 2) == all);
    check("em 1440", AsAsked(all, 4) == "a = (gl_FragCoord.x * 0.5) * b; c = vec2((gl_FragCoord.y * 0.5), (gl_FragCoord.x * 0.5)); d = gl_FragCoord.z; e = gl_FragCoord.w; f = (gl_FragCoord.y * 0.5)");
    check("em 1080", AsAsked("gl_FragCoord.x", 3) == "(gl_FragCoord.x * 0.666666687)");
    check("o vizinho", AsAsked("uint(gl_FragCoord.x) & 1u + gl_FragCoord.y", 4) == "uint(gl_FragCoord.x) & 1u + (gl_FragCoord.y * 0.5)");
    check("sem ela", AsAsked("a = b.x;", 4) == "a = b.x;" && AsAsked("", 4).empty() && AsAsked("gl_FragCoord.", 4) == "gl_FragCoord.");
    if (!wrong) puts("tamanho: ok");
    return wrong != 0;
}
