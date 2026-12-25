// SPDX-License-Identifier: GPL-2.0-or-later
// shaders/bounds.h: what is compared with the size of the buffer, and what stays as it was
#include "bounds.h"
#include <cstdio>

int main() {
    const std::string head = "#version 430\nlayout(binding = 0, std430) readonly buffer buf5\n{\n    uint data[];\n} buf5_1;\n\n"
                             "layout(binding = 1, std430) buffer buf6\n{\n    vec4 data[];\n} buf6_1;\n\nvoid main()\n{\n";
    const struct { const char *what, *from, *to; } cases[] = {
        {"um lugar fixo", "    uint a = buf5_1.data[7u];\n", "    uint a = buf5_1.data[7u];\n"},
        {"um lugar calculado", "    uint a = buf5_1.data[_9 + 1u] * 2u;\n", "    uint a = buf5_1.data[min(_9 + 1u, uint(buf5_1.data.length()) - 1u)] * 2u;\n"},
        {"o que grava", "        buf6_1.data[_9] = vec4(1.0);\n", "        if ((_9) < uint(buf6_1.data.length())) buf6_1.data[_9] = vec4(1.0);\n"},
        {"o que grava num lugar fixo", "    buf6_1.data[0u] = vec4(1.0);\n", "    buf6_1.data[0u] = vec4(1.0);\n"},
        {"um dentro do outro", "    vec4 a = buf6_1.data[buf5_1.data[_9]];\n",
         "    vec4 a = buf6_1.data[min(buf5_1.data[min(_9, uint(buf5_1.data.length()) - 1u)], uint(buf6_1.data.length()) - 1u)];\n"},
        {"outros nomes", "    uint a = xbuf5_1.data[_9] + shared_mem[_9] + numbers0.data[_9].x;\n", "    uint a = xbuf5_1.data[_9] + shared_mem[_9] + numbers0.data[_9].x;\n"},
    };
    bool bad = false;
    for (const auto& one : cases)
        if (const std::string made = Shaders::WithBounds(head + one.from + "}\n"); made != head + one.to + "}\n") std::printf("limites: %s\n%s", one.what, made.c_str()), bad = true;
    if (Shaders::WithBounds("void main() {}\n") != "void main() {}\n") std::puts("limites: sem buffers"), bad = true;
    if (!bad) std::puts("limites dos buffers nos shaders: ok");
    return bad;
}
