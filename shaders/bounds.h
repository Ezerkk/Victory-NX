// SPDX-License-Identifier: GPL-2.0-or-later
// A shader that reads past the end of a buffer gets a zero on the PS4, and what it writes there is lost. On the Switch
// nobody looks at the size, and the whole video card stops: the program that asked for it is closed. Here, a place that the
// shader calculates is compared with the size: past it, the last thing of the buffer is read, and nothing is written. What
// is at a place known beforehand stays. The idea is of OlympusPort (GPL-2.0-or-later, BoundStorageAccesses), that needed it.
#pragma once
#include <cctype>
#include <string>
#include <string_view>
#include <vector>

namespace Shaders {
inline std::string Bounded(std::string_view glsl, const std::vector<std::string>& names) {
    std::string made;
    size_t from = 0;
    for (size_t at = 0; at < glsl.size();) {
        size_t open = 0;
        const std::string* name = nullptr;
        for (const auto& one : names)
            if (!glsl.compare(at, one.size(), one) && !glsl.compare(at + one.size(), 6, ".data[")) name = &one, open = at + one.size() + 6;
        const char before = at ? glsl[at - 1] : ' ';
        if (!name || isalnum(static_cast<unsigned char>(before)) || before == '_') { ++at; continue; }
        size_t close = open, digits = open;
        for (int depth = 1; close < glsl.size(); ++close)
            if (glsl[close] == '[') ++depth;
            else if (glsl[close] == ']' && !--depth) break;
        if (close == glsl.size()) break;
        while (isdigit(static_cast<unsigned char>(glsl[digits]))) ++digits;
        if (digits > open && glsl.compare(digits, close - digits, "u") == 0) { at = close; continue; }
        const std::string place = Bounded(glsl.substr(open, close - open), names), size = "uint(" + *name + ".data.length())";
        size_t line = at;
        while (line && glsl[line - 1] == ' ') --line;
        made += glsl.substr(from, at - from);
        if (line && glsl[line - 1] == '\n') made += "if ((" + place + ") < " + size + ") " + *name + ".data[" + place + "]"; // it writes there
        else made += *name + ".data[min(" + place + ", " + size + " - 1u)]";
        from = at = close + 1;
    }
    return made.append(glsl.substr(from));
}
inline std::string WithBounds(const std::string& glsl) {
    std::vector<std::string> names;
    for (size_t at = 0; (at = glsl.find("std430) ", at)) != std::string::npos; ++at) {
        const size_t close = glsl.find("\n} ", at), end = glsl.find(";\n", close == std::string::npos ? at : close);
        if (close == std::string::npos || end == std::string::npos) break;
        names.push_back(glsl.substr(close + 3, end - close - 3));
    }
    const size_t body = glsl.find("\nvoid main()");
    return names.empty() || body == std::string::npos ? glsl : glsl.substr(0, body) + Bounded(std::string_view(glsl).substr(body), names);
}
} // namespace Shaders
