// SPDX-License-Identifier: GPL-2.0-or-later AND MIT AND BSD-3-Clause
// The image of the program on a screen that has as many pixels, or more. Three ways besides the simple one:
//
// FSR 1: Easu makes the image larger and follows its edges; Rcas brings back the small contrasts. Adapted from ffx_fsr1.h of AMD
// FidelityFX Super Resolution 1.0 (v1.20210629): the same sums, with whole texels in the place of the gathers, and with
// divisions in the place of the approximations. That where the edges go is found once for each pixel of the image (Edges), and
// not four times for each one of the screen, is an idea of Ounce2NX (upeasa_fsh.glsl), of traumzip and contributors (MIT).
//
// Sharp: the smooth image, and Rcas on it at once. The idea is also of Ounce2NX (upsharp_fsh.glsl).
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
//
// SGSR: larger and with more contrast at once, by the green alone. Adapted from sgsr1_shader_mobile_edge_direction.frag of Snapdragon
// Game Super Resolution 1 (commit d926f074): the same sums, without the modes that are not used and without what is past the end.
//
// Copyright (c) 2023, Qualcomm Innovation Center, Inc. All rights reserved.
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are met:
//
// 1. Redistributions of source code must retain the above copyright notice,
//    this list of conditions and the following disclaimer.
//
// 2. Redistributions in binary form must reproduce the above copyright notice,
//    this list of conditions and the following disclaimer in the documentation
//    and/or other materials provided with the distribution.
//
// 3. Neither the name of the copyright holder nor the names of its contributors
//    may be used to endorse or promote products derived from this software
//    without specific prior written permission.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
// AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
// IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
// ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
// LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
// CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
// SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
// INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
// CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
// ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
// POSSIBILITY OF SUCH DAMAGE.
#pragma once
#include <string>

namespace Video {
/* What they read: how much of a pixel of the image is one of the screen, the last pixel of the image, and how much of the
 * texture is one of its pixels: it may go on after the image */
struct FilterSizes { float step[2]; int last[2]; float texel[2]; };
#define FILTER_START "#version 460\nlayout(location = 0) out vec4 color;\nlayout(binding = 0) uniform sampler2D image;\n" \
                     "layout(std140, binding = 0) uniform Sizes { vec2 step_; ivec2 last; vec2 texel; } sizes;\n" \
                     "vec3 at(ivec2 p) { return texelFetch(image, clamp(p, ivec2(0), sizes.last), 0).rgb; }\n" \
                     "vec2 place() { return floor(gl_FragCoord.xy) * sizes.step_ + (0.5 * sizes.step_ - 0.5); }\n"
#define FILTER_LUMA "float luma(vec3 c) { return c.b * 0.5 + (c.r * 0.5 + c.g); }\n"
#define FILTER_CONTRAST R"(
vec3 contrast(vec3 b, vec3 d, vec3 e, vec3 f, vec3 h, float much) {
    vec3 least = min(min(b, d), min(f, h)), most = max(max(b, d), max(f, h));
    vec3 low = min(least, e) / max(4.0 * most, vec3(1.0e-5)), high = (1.0 - max(most, e)) / min(4.0 * least - 4.0, vec3(-1.0e-5));
    vec3 lobes = max(-low, high);
    float lobe = max(-0.1875, min(max(max(lobes.r, lobes.g), lobes.b), 0.0)) * much;
    return clamp((lobe * (b + d + h + f) + e) / (4.0 * lobe + 1.0), 0.0, 1.0);
}
)"
/* One triangle that covers the screen */
inline const std::string FilterVertex = "#version 460\nvoid main() { gl_Position = vec4(gl_VertexID == 1 ? 3.0 : -1.0, gl_VertexID == 2 ? 3.0 : -1.0, 0.0, 1.0); }\n";
/* For Easu, of a pixel of the image and the ones around it: where the light goes, and how much of an edge that is. The first and the last
 * are outside of the image, on each side: Easu reads four of these, mixed as the place of its pixel says */
inline const std::string FilterEdges = FILTER_START FILTER_LUMA R"(
void main() {
    ivec2 p = ivec2(gl_FragCoord.xy) - 1;
    float a = luma(at(p + ivec2(0, -1))), b = luma(at(p + ivec2(-1, 0))), c = luma(at(p)), d = luma(at(p + ivec2(1, 0))), e = luma(at(p + ivec2(0, 1)));
    float x = d - b, y = e - a;
    float lx = clamp(abs(x) / max(max(abs(d - c), abs(c - b)), 1.0e-5), 0.0, 1.0);
    float ly = clamp(abs(y) / max(max(abs(e - c), abs(c - a)), 1.0e-5), 0.0, 1.0);
    color = vec4(x, y, lx * lx + ly * ly, 1.0);
}
)";
inline const std::string FilterEasu = FILTER_START R"(
layout(binding = 1) uniform sampler2D edges;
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
void main() {
    vec2 pp = place(), fp = floor(pp);
    pp -= fp;
    ivec2 p = ivec2(fp);
    vec3 b = at(p + ivec2(0, -1)), c = at(p + ivec2(1, -1));
    vec3 e = at(p + ivec2(-1, 0)), f = at(p), g = at(p + ivec2(1, 0)), h = at(p + ivec2(2, 0));
    vec3 i = at(p + ivec2(-1, 1)), j = at(p + ivec2(0, 1)), k = at(p + ivec2(1, 1)), l = at(p + ivec2(2, 1));
    vec3 n = at(p + ivec2(0, 2)), o = at(p + ivec2(1, 2));
    vec3 edge = textureLod(edges, (fp + pp + 1.5) / vec2(sizes.last + 3), 0.0).xyz;
    vec2 dir = edge.xy;
    float len = edge.z;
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
inline const std::string FilterRcas = FILTER_START FILTER_CONTRAST R"(
void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    color = vec4(contrast(at(p + ivec2(0, -1)), at(p + ivec2(-1, 0)), at(p), at(p + ivec2(1, 0)), at(p + ivec2(0, 1)), 0.8408964), 1.0);
}
)";
inline const std::string FilterSharp = FILTER_START FILTER_CONTRAST R"(
vec3 tap(vec2 p) { return textureLod(image, (clamp(p, vec2(0.0), vec2(sizes.last)) + 0.5) * sizes.texel, 0.0).rgb; }
void main() {
    vec2 p = place(), s = sizes.step_;
    color = vec4(contrast(tap(p + vec2(0.0, -s.y)), tap(p + vec2(-s.x, 0.0)), tap(p), tap(p + vec2(s.x, 0.0)), tap(p + vec2(0.0, s.y)), 1.0), 1.0);
}
)";
/* The two last rows and columns are only smooth: the four that it reads at once would come from outside of the image */
inline const std::string FilterSgsr = FILTER_START R"(
vec2 weigh(float dx, float dy, float c, vec3 data) {
    float away = dx * data.z + dy * data.y;
    float x = dx * dx + dy * dy + away * away * (clamp(c * c * data.x, 0.0, 1.0) * 0.7 - 1.0);
    float a = x - 4.0, b = x * a - a;
    float w = b * (a * a);
    return vec2(w, w * c);
}
vec4 four(vec2 corner) { return textureGather(image, corner * sizes.texel, 1); }
void main() {
    vec2 p = place(), fp = floor(p), pl = p - fp;
    vec3 c = textureLod(image, (clamp(p, vec2(0.0), vec2(sizes.last)) + 0.5) * sizes.texel, 0.0).rgb;
    color = vec4(c, 1.0);
    if (any(greaterThan(ivec2(fp) + 2, sizes.last))) return;
    vec2 corner = fp + vec2(0.0, 1.0);
    vec4 left = four(corner);
    if (abs(left.z - left.y) + abs(c.g - left.y) + abs(c.g - left.z) <= 8.0 / 255.0) return;
    vec4 right = four(corner + vec2(2.0, 0.0));
    vec4 other = vec4(four(corner + vec2(1.0, -1.0)).wz, four(corner + vec2(1.0, 1.0)).yx);
    float mean = (left.y + left.z + right.x + right.w) * 0.25;
    left -= mean;
    right -= mean;
    other -= mean;
    float all = 10.14185 / max(dot(abs(left) + abs(right) + abs(other), vec4(1.0)), 1.0e-5);
    float across = right.x - left.z, back = right.w - left.y;
    vec2 delta = vec2(across + back, across - back);
    vec3 data = vec3(all * all, delta * inversesqrt(dot(delta, delta) + 3.075740e-05));
    vec2 sum = weigh(pl.x, pl.y + 1.0, other.x, data) + weigh(pl.x - 1.0, pl.y + 1.0, other.y, data) + weigh(pl.x - 1.0, pl.y - 2.0, other.z, data) +
               weigh(pl.x, pl.y - 2.0, other.w, data) + weigh(pl.x + 1.0, pl.y - 1.0, left.x, data) + weigh(pl.x, pl.y - 1.0, left.y, data) +
               weigh(pl.x, pl.y, left.z, data) + weigh(pl.x + 1.0, pl.y, left.w, data) + weigh(pl.x - 1.0, pl.y - 1.0, right.x, data) +
               weigh(pl.x - 2.0, pl.y - 1.0, right.y, data) + weigh(pl.x - 2.0, pl.y, right.z, data) + weigh(pl.x - 1.0, pl.y, right.w, data);
    float least = min(min(left.y, left.z), min(right.x, right.w)), most = max(max(left.y, left.z), max(right.x, right.w));
    float more = clamp(clamp(2.0 * sum.y / sum.x, least, most) - (c.g - mean), -23.0 / 255.0, 23.0 / 255.0);
    color = vec4(clamp(c + more, 0.0, 1.0), 1.0);
}
)";
#undef FILTER_EASU
#undef FILTER_CONTRAST
#undef FILTER_LUMA
/* For the frames made between two (between.h): where the image is no longer as its copy, 0 for the same and 1 for what anyone sees. Four places
 * for each pixel */
inline const std::string FilterSigns = FILTER_START R"(
layout(binding = 1) uniform sampler2D before;
void main() {
    float most = 0.0;
    for (int i = 0; i < 4; ++i) {
        vec2 at = (floor(gl_FragCoord.xy) + vec2(0.25 + 0.5 * float(i & 1), 0.25 + 0.5 * float(i >> 1))) * sizes.step_ * sizes.texel;
        vec3 d = abs(textureLod(image, at, 0.0).rgb - textureLod(before, at, 0.0).rgb);
        most = max(most, max(d.r, max(d.g, d.b)));
    }
    color = vec4(clamp(most * 42.5 - 0.33, 0.0, 1.0));
}
)";
/* How different two frames are, from 0 to 1. Of 16x9 parts of the image, the mean color of each one against the nearest one among the same part
 * of the other frame and the ones around it: what only moves changes little. With pairs of real images: 0.05 for a camera that moves 60 pixels,
 * 0.09 for one that turns 10 degrees, and 0.17 for two places */
inline const std::string FilterChange = R"(#version 460
layout(local_size_x = 16, local_size_y = 9) in;
layout(binding = 0) uniform sampler2D image;
layout(binding = 1) uniform sampler2D before;
layout(std430, binding = 0) writeonly buffer Result { float changed; };
shared vec3 now[144], old[144];
shared vec2 far[144];
float most(vec3 v) { return max(v.r, max(v.g, v.b)); }
void main() {
    ivec2 part = ivec2(gl_LocalInvocationID.xy);
    int me = part.y * 16 + part.x;
    vec3 a = vec3(0.0), b = vec3(0.0);
    for (int i = 0; i < 16; ++i) {
        vec2 at = (vec2(part * 4 + ivec2(i & 3, i >> 2)) + 0.5) / vec2(64.0, 36.0);
        a += textureLod(image, at, 0.0).rgb;
        b += textureLod(before, at, 0.0).rgb;
    }
    now[me] = a = a / 16.0;
    old[me] = b = b / 16.0;
    memoryBarrierShared();
    barrier();
    vec2 least = vec2(1.0);
    for (int y = max(part.y - 1, 0); y <= min(part.y + 1, 8); ++y)
        for (int x = max(part.x - 1, 0); x <= min(part.x + 1, 15); ++x)
            least = min(least, vec2(most(abs(a - old[y * 16 + x])), most(abs(b - now[y * 16 + x]))));
    far[me] = least;
    memoryBarrierShared();
    barrier();
    if (me != 0) return;
    vec2 sum = vec2(0.0);
    for (int i = 0; i < 144; ++i) sum += far[i];
    changed = max(sum.x, sum.y) / 144.0;
}
)";
/* The whole screen as FilterVertex, or nothing when they are not that different */
#define FILTER_CUT "0.07"
inline const std::string FilterVertexIf = "#version 460\nlayout(std430, binding = 0) readonly buffer Result { float changed; };\nvoid main() { gl_Position = changed > " FILTER_CUT " ? vec4(gl_VertexID == 1 ? 3.0 : -1.0, gl_VertexID == 2 ? 3.0 : -1.0, 0.0, 1.0) : vec4(2.0, 2.0, 0.0, 1.0); }\n";
inline const std::string FilterSame = FILTER_START "void main() { color = vec4(texelFetch(image, ivec2(gl_FragCoord.xy), 0).rgb, 1.0); }\n";
constexpr float FilterCut = 0.07f;
#undef FILTER_CUT
#undef FILTER_START
} // namespace Video
