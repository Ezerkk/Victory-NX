// SPDX-License-Identifier: GPL-2.0-or-later
// shaders/constants.h: what becomes a uniform block, what stays and what the shader reads
#include "constants.h"
#include <cstdio>

static std::string Buffer(int binding, const std::string& name, const char* type, const char* kind = "readonly buffer") {
    return "layout(binding = " + std::to_string(binding) + ", std430) " + kind + " " + name + "\n{\n    " + type + " data[];\n} " + name + "_1;\n";
}
static bool bad;
static void Check(const char* what, bool good) { if (!good) { std::printf("constantes: %s\n", what); bad = true; } }
int main() {
    const auto has = [](const std::string& all, const char* part) { return all.find(part) != std::string::npos; };
    std::vector<int> storage = {0, 1, 1, 2, 3, 14, 4}, constants;
    const std::string made = Shaders::WithConstants(
        "#version 430\n" + Buffer(0, "buf5", "uint") + Buffer(1, "buf51", "float") + Buffer(1, "buf52", "uint") + Buffer(2, "buf6", "uint", "buffer") +
        Buffer(3, "buf7", "uint") + Buffer(14, "buf8", "uint") + Buffer(4, "buf9", "uint8_t") +
        "void main()\n{\n    a = buf5_1.data[0u] + buf5_1.data[7u] + buf51_1.data[6u] + buf52_1.data[16383u];\n"
        "    b = buf6_1.data[1u] + buf7_1.data[_9 + 1u] + buf7_1.data[4u] + buf7_1.data[16384u] + buf8_1.data[3u] + buf9_1.data[2u];\n}\n", storage, constants);
    Check("as leituras", has(made, "a = numbers0.data[0].x + numbers0.data[1].w + uintBitsToFloat(numbers1.data[1].z) + numbers1.data[4095].w;"));
    Check("o que fica", has(made, "b = buf6_1.data[1u] + buf7_1.data[_9 + 1u] + numbers3.data[1].x + buf7_1.data[16384u] + buf8_1.data[3u] + buf9_1.data[2u];"));
    Check("as declarações que saem", !has(made, "buf5\n") && !has(made, "buf51\n") && !has(made, "buf52\n"));
    Check("as que ficam", has(made, "buffer buf6\n") && has(made, "buffer buf7\n") && has(made, "buffer buf8\n") && has(made, "buffer buf9\n"));
    Check("os blocos", has(made, "layout(binding = 2, std140) uniform Numbers0 { uvec4 data[4096]; } numbers0;\n") && has(made, "layout(binding = 5, std140) uniform Numbers3 "));
    Check("um bloco para dois tipos", made.find("uniform Numbers1 ") == made.rfind("uniform Numbers1 ") && has(made, "uniform Numbers1 "));
    Check("as listas", storage == std::vector<int>{2, 3, 14, 4} && constants == std::vector<int>{0, 1, 3});
    storage = {}, constants = {};
    Check("sem buffers, igual", Shaders::WithConstants("void main() {}\n", storage, constants) == "void main() {}\n" && constants.empty());
    if (!bad) std::puts("constantes dos shaders: ok");
    if (bad) std::puts(made.c_str());
    return bad;
}
