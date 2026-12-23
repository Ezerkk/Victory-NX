// SPDX-License-Identifier: GPL-2.0-or-later
// What a shader only reads, at places known when it is translated, comes from a uniform block. The recompiler makes every
// buffer a storage buffer, and there each read is one of memory, with a check of the size; what is in a uniform block is an
// operand of the instructions, at no cost. A buffer also read at other places stays in both.
#pragma once
#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>
#include <vector>

namespace Shaders {
constexpr int FirstConstants = 2, MostUniforms = 16; // the buffer N is the uniform block N + 2: 0 and 1 have an owner
constexpr unsigned ConstantBytes = 0x10000;          // the largest of the video card

/* storage: the numbers of the storage buffers, one for each declaration. What is not one any more leaves it. constants:
 * the numbers of the ones that are uniform blocks now */
inline std::string WithConstants(std::string glsl, std::vector<int>& storage, std::vector<int>& constants) {
    constexpr std::string_view start = "layout(binding = ", middle = ", std430) readonly buffer ";
    for (size_t at = 0; (at = glsl.find(start, at)) != std::string::npos;) {
        const size_t declared = at;
        size_t p = at += start.size();
        int number = 0;
        while (p < glsl.size() && isdigit(static_cast<unsigned char>(glsl[p])) && number < 1000) number = number * 10 + (glsl[p++] - '0');
        if (glsl.compare(p, middle.size(), middle) || number + FirstConstants >= MostUniforms) continue;
        const size_t open = glsl.find("\n{\n", p), close = glsl.find("\n} ", p), end = glsl.find(";\n", close == std::string::npos ? p : close);
        if (open == std::string::npos || close == std::string::npos || end == std::string::npos || open > close) continue;
        const std::string member = glsl.substr(open + 3, close - open - 3), name = glsl.substr(close + 3, end - close - 3);
        const bool real = member == "    float data[];";
        if (!real && member != "    uint data[];") continue;
        const std::string block = "numbers" + std::to_string(number), access = name + ".data[";
        std::string body;
        bool some = false, others = false;
        size_t from = end + 2;
        for (size_t use = from; (use = glsl.find(name + ".", use)) != std::string::npos; ++use) {
            const char before = glsl[use - 1];
            if (isalnum(static_cast<unsigned char>(before)) || before == '_') continue;
            unsigned index = 0;
            size_t q = use + access.size();
            const size_t digits = q;
            const bool array = !glsl.compare(use, access.size(), access);
            while (array && q < glsl.size() && isdigit(static_cast<unsigned char>(glsl[q])) && index < ConstantBytes) index = index * 10 + unsigned(glsl[q++] - '0');
            if (!array || q == digits || glsl.compare(q, 2, "u]") || index >= ConstantBytes / 4) { others = true; continue; }
            const std::string read = block + ".data[" + std::to_string(index / 4) + "]." + "xyzw"[index % 4];
            body += glsl.substr(from, use - from) + (real ? "uintBitsToFloat(" + read + ")" : read);
            from = q + 2;
            some = true;
        }
        if (!some) continue;
        body += glsl.substr(from);
        std::string head = glsl.substr(0, declared);
        if (std::find(constants.begin(), constants.end(), number) == constants.end()) {
            constants.push_back(number);
            head += "layout(binding = " + std::to_string(number + FirstConstants) + ", std140) uniform Numbers" + std::to_string(number) +
                    " { uvec4 data[" + std::to_string(ConstantBytes / 16) + "]; } " + block + ";\n";
        }
        if (others) head += glsl.substr(declared, end + 2 - declared);
        else if (const auto gone = std::find(storage.begin(), storage.end(), number); gone != storage.end()) storage.erase(gone);
        at = head.size();
        glsl = head + body;
    }
    return glsl;
}
} // namespace Shaders
