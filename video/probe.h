// SPDX-License-Identifier: GPL-2.0-or-later
// A copy of a translated pixel shader that also writes, in a storage buffer, the smallest and the largest value of each
// of its inputs and of the coordinates it reads each 2D texture with: to find out where a number grows too large. Only
// for the photos asked by hand; the image it draws is the same.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <regex>
#include <string>

namespace Video {
constexpr uint32_t ProbeInputs = 32, ProbeUnits = 16;
constexpr uint32_t ProbeWords = (ProbeInputs * 4 + ProbeUnits * 2) * 2;
/* What is noted at i: the input at location L, component c, is i = 4 * L + c; the coordinate c of the texture unit U is
   i = 4 * ProbeInputs + 2 * U + c. Word 2 * i keeps the largest value, word 2 * i + 1 the largest of its opposite, as
   floats turned into integers that keep their order. 0: nothing was noted. */
inline uint32_t ProbeInput(uint32_t location, uint32_t c) { return 4 * location + c; }
inline uint32_t ProbeTexture(uint32_t unit, uint32_t c) { return 4 * ProbeInputs + 2 * unit + c; }
inline float ProbeValue(uint32_t key) {
    const uint32_t bits = key & 0x80000000u ? key & 0x7fffffffu : ~key;
    float f;
    std::memcpy(&f, &bits, 4);
    return f;
}

/* Empty when the shader is not as expected */
inline std::string Probe(const std::string& glsl, uint32_t binding) {
    static const std::string start = "void main()\n{\n";
    const size_t main_at = glsl.find(start);
    if (main_at == std::string::npos || glsl.find("probe_") != std::string::npos) return {};
    std::string head = glsl.substr(0, main_at), body = glsl.substr(main_at + start.size());
    std::string notes, helpers = "layout(binding = " + std::to_string(binding) + ", std430) buffer ProbeBlock { uint probe_words[]; };\n"
        "uint probe_key(float v) { uint k = floatBitsToUint(v); return (k & 0x80000000u) != 0u ? ~k : (k | 0x80000000u); }\n"
        "void probe_note(uint at, float v) { atomicMax(probe_words[at * 2u], probe_key(v)); atomicMax(probe_words[at * 2u + 1u], probe_key(-v)); }\n";
    static const std::regex input(R"(layout\(location = (\d+)\) (?:(?:flat|noperspective|centroid|sample) )*in (float|vec2|vec3|vec4) (\w+);)");
    for (std::sregex_iterator it(head.begin(), head.end(), input), end; it != end; ++it) {
        const uint32_t location = uint32_t(std::stoul((*it)[1]));
        if (location >= ProbeInputs) continue;
        const std::string type = (*it)[2], name = (*it)[3];
        const uint32_t size = type == "float" ? 1 : uint32_t(type[3] - '0');
        for (uint32_t c = 0; c < size; ++c)
            notes += "    probe_note(" + std::to_string(ProbeInput(location, c)) + "u, " + name + (size == 1 ? "" : std::string(".") + "xyzw"[c]) + ");\n";
    }
    static const std::regex sampler(R"(uniform sampler2D tex(\d+);)");
    for (std::sregex_iterator it(head.begin(), head.end(), sampler), end; it != end; ++it) {
        const uint32_t unit = uint32_t(std::stoul((*it)[1]));
        if (unit >= ProbeUnits) continue;
        const std::string u = std::to_string(unit), x = std::to_string(ProbeTexture(unit, 0)), y = std::to_string(ProbeTexture(unit, 1));
        const std::string note = "probe_note(" + x + "u, c.x); probe_note(" + y + "u, c.y); ";
        helpers += "vec4 probe_texture" + u + "(sampler2D s, vec2 c) { " + note + "return texture(s, c); }\n"
                   "vec4 probe_texture" + u + "(sampler2D s, vec2 c, float b) { " + note + "return texture(s, c, b); }\n"
                   "vec4 probe_lod" + u + "(sampler2D s, vec2 c, float l) { " + note + "return textureLod(s, c, l); }\n";
        for (const auto& [from, to] : {std::pair{"texture(tex" + u + ", ", "probe_texture" + u + "(tex" + u + ", "},
                                       std::pair{"textureLod(tex" + u + ", ", "probe_lod" + u + "(tex" + u + ", "}})
            for (size_t at = 0; (at = body.find(from, at)) != std::string::npos; at += to.size()) body.replace(at, from.size(), to);
    }
    return head + helpers + start + notes + body;
}
} // namespace Video
