// SPDX-License-Identifier: GPL-2.0-or-later
// How a vertex shader finds a position, when it only does simple arithmetic with inputs, constants and numbers
#pragma once
#include <cmath>
#include <cstdint>
#include <vector>

namespace Shaders {
struct Term {
    enum Kind : uint8_t { Number, Input, Constant, Add, Multiply, MultiplyAdd, Max } kind;
    uint32_t a = 0, b = 0, c = 0; /* terms before it; or the location and the part of an input; or a buffer and which number in it */
    float number = 0;
};
struct Position {
    std::vector<Term> terms; /* none: it is not that simple */
    uint32_t parts[4] = {};  /* x, y, z and w */
    static constexpr size_t Most = 96;
    /* input(location, part, to) and constant(buffer, index, to) give a number, or false */
    template <typename I, typename C> bool Find(float (&to)[4], I input, C constant) const {
        float value[Most];
        if (terms.empty() || terms.size() > Most) return false;
        for (size_t i = 0; i < terms.size(); ++i) {
            const Term& t = terms[i];
            switch (t.kind) {
            case Term::Number: value[i] = t.number; break;
            case Term::Input: if (!input(t.a, t.b, value[i])) return false; break;
            case Term::Constant: if (!constant(t.a, t.b, value[i])) return false; break;
            case Term::Add: value[i] = value[t.a] + value[t.b]; break;
            case Term::Multiply: value[i] = value[t.a] * value[t.b]; break;
            case Term::Max: value[i] = std::fmax(value[t.a], value[t.b]); break;
            case Term::MultiplyAdd: value[i] = std::fma(value[t.a], value[t.b], value[t.c]); break;
            }
        }
        for (int i = 0; i < 4; ++i) to[i] = value[parts[i]];
        return true;
    }
};
} // namespace Shaders
