// SPDX-License-Identifier: GPL-2.0-or-later
// The PS4 draws a rectangle from three corners; here a shader makes the fourth one, for the locations that the vertex shader
// writes. Adapted from RectListGeometryShader of switch/gpulib/shim/gow3_render_common.cpp of OlympusPort, by KaueSantosOFC.
#pragma once
#include <string>
#include <vector>

namespace Video {
inline std::string Corners(const std::vector<int>& outputs) {
    std::string s = "#version 430\nlayout(triangles) in;\nlayout(triangle_strip, max_vertices = 4) out;\n"
                    "in gl_PerVertex { vec4 gl_Position; } gl_in[];\nout gl_PerVertex { vec4 gl_Position; };\n";
    const auto each = [&](auto&& text) { for (const int o : outputs) s += text(std::to_string(o)); };
    each([](const std::string& l) { return "layout(location = " + l + ") in vec4 vin" + l + "[];\nlayout(location = " + l + ") out vec4 vout" + l + ";\n"; });
    s += "void put(int i) {\n    gl_Position = gl_in[i].gl_Position;\n";
    each([](const std::string& l) { return "    vout" + l + " = vin" + l + "[i];\n"; });
    s += "    EmitVertex();\n}\nbool corner(int i) {\n"
         "    vec2 p = gl_in[i].gl_Position.xy, a = gl_in[(i + 1) % 3].gl_Position.xy, b = gl_in[(i + 2) % 3].gl_Position.xy;\n"
         "    return (p.x == a.x && p.y == b.y) || (p.y == a.y && p.x == b.x);\n}\n"
         "void main() {\n    int c = corner(1) ? 1 : (corner(2) ? 2 : 0);\n    int a = c == 2 ? 0 : c + 1, b = c == 0 ? 2 : c - 1;\n"
         "    put(c); put(a); put(b);\n    gl_Position = gl_in[a].gl_Position + gl_in[b].gl_Position - gl_in[c].gl_Position;\n";
    each([](const std::string& l) { return "    vout" + l + " = vin" + l + "[a] + vin" + l + "[b] - vin" + l + "[c];\n"; });
    return s + "    EmitVertex();\n}\n";
}
} // namespace Video
