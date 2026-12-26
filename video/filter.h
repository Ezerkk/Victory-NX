// SPDX-License-Identifier: GPL-2.0-or-later AND MIT
// The image of the program on a screen that has as many pixels, or more: FSR 1. Easu makes the image larger and follows its
// edges; Rcas brings back the small contrasts. Adapted from ffx_fsr1.h of AMD FidelityFX Super Resolution 1.0 (v1.20210629):
// the same sums, with whole texels in the place of the gathers, and with divisions in the place of the approximations.
//
// Copyright (c) 2021 Advanced Micro Devices, Inc. All rights reserved.
// Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation
// files(the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy,
// modify, merge, publish, distribute, sublicense, and / or sell copies of the Software, and to permit persons to whom the
// Software is furnished to do so, subject to the following conditions :
// The above copyright notice and this permission notice shall be included in all copies or substantial portions of the
// Software.
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE
// WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.IN NO EVENT SHALL THE AUTHORS OR
// COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE,
// ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
#pragma once
#include <string>

namespace Video {
/* What both read: how much of a pixel of the image is one of the screen, and the last pixel of the image */
struct FilterSizes { float step[2]; int last[2]; };
#define FILTER_START "#version 460\nlayout(location = 0) out vec4 color;\nlayout(binding = 0) uniform sampler2D image;\n" \
                     "layout(std140, binding = 0) uniform Sizes { vec2 step_; ivec2 last; } sizes;\n"
/* One triangle that covers the screen */
inline const std::string FilterVertex = "#version 460\nvoid main() { gl_Position = vec4(gl_VertexID == 1 ? 3.0 : -1.0, gl_VertexID == 2 ? 3.0 : -1.0, 0.0, 1.0); }\n";
inline const std::string FilterEasu = FILTER_START R"(
vec3 at(ivec2 p) { return texelFetch(image, clamp(p, ivec2(0), sizes.last), 0).rgb; }
float luma(vec3 c) { return c.b * 0.5 + (c.r * 0.5 + c.g); }
void tap(inout vec3 sum, inout float weight, vec2 off, vec2 dir, vec2 len, float lob, float clip, vec3 c) {
    vec2 v = vec2(off.x * dir.x + off.y * dir.y, off.x * -dir.y + off.y * dir.x) * len;
    float d2 = min(v.x * v.x + v.y * v.y, clip);
    float b = 2.0 / 5.0 * d2 - 1.0, a = lob * d2 - 1.0;
    b *= b;
    a *= a;
    b = 25.0 / 16.0 * b - (25.0 / 16.0 - 1.0);
    float w = b * a;
    sum += c * w;
    weight += w;
}
void set(inout vec2 dir, inout float len, float w, float a, float b, float c, float d, float e) {
    float x = d - b, y = e - a;
    dir += vec2(x, y) * w;
    float lx = clamp(abs(x) / max(max(abs(d - c), abs(c - b)), 1.0e-5), 0.0, 1.0);
    float ly = clamp(abs(y) / max(max(abs(e - c), abs(c - a)), 1.0e-5), 0.0, 1.0);
    len += (lx * lx + ly * ly) * w;
}
void main() {
    vec2 pp = floor(gl_FragCoord.xy) * sizes.step_ + (0.5 * sizes.step_ - 0.5), fp = floor(pp);
    pp -= fp;
    ivec2 p = ivec2(fp);
    vec3 b = at(p + ivec2(0, -1)), c = at(p + ivec2(1, -1));
    vec3 e = at(p + ivec2(-1, 0)), f = at(p), g = at(p + ivec2(1, 0)), h = at(p + ivec2(2, 0));
    vec3 i = at(p + ivec2(-1, 1)), j = at(p + ivec2(0, 1)), k = at(p + ivec2(1, 1)), l = at(p + ivec2(2, 1));
    vec3 n = at(p + ivec2(0, 2)), o = at(p + ivec2(1, 2));
    float bL = luma(b), cL = luma(c), eL = luma(e), fL = luma(f), gL = luma(g), hL = luma(h);
    float iL = luma(i), jL = luma(j), kL = luma(k), lL = luma(l), nL = luma(n), oL = luma(o);
    vec2 dir = vec2(0.0);
    float len = 0.0;
    set(dir, len, (1.0 - pp.x) * (1.0 - pp.y), bL, eL, fL, gL, jL);
    set(dir, len, pp.x * (1.0 - pp.y), cL, fL, gL, hL, kL);
    set(dir, len, (1.0 - pp.x) * pp.y, fL, iL, jL, kL, nL);
    set(dir, len, pp.x * pp.y, gL, jL, kL, lL, oL);
    float size = dir.x * dir.x + dir.y * dir.y;
    dir = size < 1.0 / 32768.0 ? vec2(1.0, 0.0) : dir * inversesqrt(size);
    len *= 0.5;
    len *= len;
    float stretch = (dir.x * dir.x + dir.y * dir.y) / max(abs(dir.x), abs(dir.y));
    vec2 len2 = vec2(1.0 + (stretch - 1.0) * len, 1.0 - 0.5 * len);
    float lob = 0.5 + (1.0 / 4.0 - 0.04 - 0.5) * len, clip = 1.0 / lob;
    vec3 sum = vec3(0.0);
    float weight = 0.0;
    tap(sum, weight, vec2(0.0, -1.0) - pp, dir, len2, lob, clip, b);
    tap(sum, weight, vec2(1.0, -1.0) - pp, dir, len2, lob, clip, c);
    tap(sum, weight, vec2(-1.0, 1.0) - pp, dir, len2, lob, clip, i);
    tap(sum, weight, vec2(0.0, 1.0) - pp, dir, len2, lob, clip, j);
    tap(sum, weight, vec2(0.0, 0.0) - pp, dir, len2, lob, clip, f);
    tap(sum, weight, vec2(-1.0, 0.0) - pp, dir, len2, lob, clip, e);
    tap(sum, weight, vec2(1.0, 1.0) - pp, dir, len2, lob, clip, k);
    tap(sum, weight, vec2(2.0, 1.0) - pp, dir, len2, lob, clip, l);
    tap(sum, weight, vec2(2.0, 0.0) - pp, dir, len2, lob, clip, h);
    tap(sum, weight, vec2(1.0, 0.0) - pp, dir, len2, lob, clip, g);
    tap(sum, weight, vec2(1.0, 2.0) - pp, dir, len2, lob, clip, o);
    tap(sum, weight, vec2(0.0, 2.0) - pp, dir, len2, lob, clip, n);
    vec3 least = min(min(f, g), min(j, k)), most = max(max(f, g), max(j, k));
    color = vec4(clamp(sum / weight, least, most), 1.0);
}
)";
/* How much of it: 0.84 is a quarter of a stop less than all, as shadPS4 starts */
inline const std::string FilterRcas = FILTER_START R"(
vec3 at(ivec2 p) { return texelFetch(image, clamp(p, ivec2(0), sizes.last), 0).rgb; }
void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    vec3 b = at(p + ivec2(0, -1)), d = at(p + ivec2(-1, 0)), e = at(p), f = at(p + ivec2(1, 0)), h = at(p + ivec2(0, 1));
    vec3 least = min(min(b, d), min(f, h)), most = max(max(b, d), max(f, h));
    vec3 low = min(least, e) / max(4.0 * most, vec3(1.0e-5)), high = (1.0 - max(most, e)) / min(4.0 * least - 4.0, vec3(-1.0e-5));
    vec3 lobes = max(-low, high);
    float lobe = max(-0.1875, min(max(max(lobes.r, lobes.g), lobes.b), 0.0)) * 0.8408964;
    color = vec4(clamp((lobe * (b + d + h + f) + e) / (4.0 * lobe + 1.0), 0.0, 1.0), 1.0);
}
)";
#undef FILTER_START
} // namespace Video
