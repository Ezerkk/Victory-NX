// SPDX-License-Identifier: GPL-2.0-or-later
// What is found out from the text of a translated shader, with pieces as SPIRV-Cross writes them
#include "glsl.h"
#include <cstdio>

int main() {
    const std::string start = "#version 430\nlayout(binding = 0) uniform sampler2D tex0;\nlayout(binding = 1) uniform sampler2DShadow tex1;\n"
                              "layout(binding = 12) uniform sampler2D tex12;\nlayout(location = 0) out vec4 frag_color0;\n",
                      reads = "layout(binding = 0, std430) readonly buffer buf5\n{\n    uint data[];\n} buf5_1;\n",
                      main = "void main()\n{\n    vec4 _7 = texture(tex0, vec2(1.0));\n", end = "    frag_color0 = _7;\n}\n";
    unsigned wrong = 0;
    const auto check = [&](const char* what, bool got, bool wanted) { if (got != wanted) printf("shaders: %s: %d\n", what, got), ++wrong; };
    check("só cores", Video::OnlyColors(start + main + end), true);
    check("lê um buffer", Video::OnlyColors(start + reads + main + end), true);
    check("grava num buffer", Video::OnlyColors(start + reads + "layout(binding = 1, std430) buffer buf6\n{\n    uint data[];\n} buf6_1;\n" + main + end), false);
    for (const char* line : {"    if (_86)\n    {\n        discard;\n    }\n", "    demote;\n", "    gl_FragDepth = _7.x;\n", "    gl_SampleMask[0] = 1;\n", "    imageStore(img0, ivec2(0), _7);\n",
                             "    uint _9 = atomicAdd(buf6_1.data[0], 1u);\n"})
        check(line, Video::OnlyColors(start + main + line + end), false);
    const std::string pixels = start + main + "    vec4 _8 = texelFetch(tex12, ivec2(1), 0);\n    ivec2 _9 = textureSize(tex1, 0);\n" + end;
    check("coordenadas de 0 a 1", Video::InPixels(pixels, 0), false);
    check("tamanho", Video::InPixels(pixels, 1), true);
    check("pontos", Video::InPixels(pixels, 12), true);
    check("um nome que é o começo de outro", Video::InPixels(start + main + "    vec4 _8 = texelFetch(tex12, ivec2(1), 0);\n" + end, 1), false);
    if (!wrong) puts("texto dos shaders: ok");
    return wrong != 0;
}
