/* SPDX-License-Identifier: GPL-2.0-or-later
 * A shader of pixels by chance, for the corners of vs-people.glsl: always the same one for a number. On the PC (same.c) and
 * on the console (switch/test_compiler.c). */
#ifndef UAM_RANDOM_H
#define UAM_RANDOM_H
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
typedef struct { char *text; size_t size, used; uint32_t next; } Chance;
static uint32_t chance(Chance *c, uint32_t count) { c->next ^= c->next << 13, c->next ^= c->next >> 17, c->next ^= c->next << 5; return (c->next >> 8) % count; }
static void __attribute__((format(printf, 2, 3))) add(Chance *c, const char *format, ...) {
    va_list arguments;
    va_start(arguments, format);
    const int size = vsnprintf(c->text + c->used, c->size - c->used, format, arguments);
    va_end(arguments);
    if (size > 0) c->used += (size_t)size < c->size - c->used ? (size_t)size : c->size - c->used - 1;
}
static const char *letter(Chance *c) { static const char *const all[4] = {"x", "y", "z", "w"}; return all[chance(c, 4)]; }
static void one_value(Chance *c) { /* of a vector of four */
    static const char *const names[] = {"color", "normal", "tangent", "across", "world", "v0", "v1", "v2", "v3", "v0", "v1", "v2"};
    const uint32_t which = chance(c, 14);
    if (which < 12) add(c, "%s%s", names[which], (const char *const[]){"", "", ".wzyx", ".yzxw", ".xxyy"}[chance(c, 5)]);
    else if (which == 12) add(c, "numbers.at[%u]", chance(c, 16));
    else add(c, "numbers.at[(kind.%s & 7) + %u]", letter(c), chance(c, 4));
}
static void statement(Chance *c, int depth) {
    const uint32_t kind = chance(c, depth ? 14 : 11), to = chance(c, 4);
    if (kind >= 11) {
        if (kind == 13) add(c, "for (int i%d = 0; i%d < %u; ++i%d) {\n", depth, depth, 2 + chance(c, 3), depth);
        else {
            add(c, "if ("), one_value(c), add(c, ".%s %s ", letter(c), (const char *const[]){"<", ">", ">=", "<="}[chance(c, 4)]);
            one_value(c), add(c, ".%s%s) {\n", letter(c), chance(c, 3) ? "" : " && color.x > 0.3");
        }
        for (uint32_t i = 1 + chance(c, 3); i; --i) statement(c, depth - 1);
        if (kind == 12) { add(c, "} else {\n"); statement(c, depth - 1); }
        add(c, "}\n");
        return;
    }
    add(c, "v%u = ", to);
    const char *const before[11] = {"", "", "", "min(", "max(", "clamp(", "fract(", "0.5 * abs(", "vec4(dot(", "texture(image, (", "vec4(sqrt(abs("};
    add(c, "%s", before[kind]);
    one_value(c);
    if (kind == 0) add(c, " * "), one_value(c), add(c, " + "), one_value(c);
    else if (kind == 1) add(c, " * 0.7 - "), one_value(c);
    else if (kind == 2) add(c, " * "), one_value(c);
    else if (kind == 3 || kind == 4) add(c, ", "), one_value(c), add(c, ")");
    else if (kind == 5) add(c, " + "), one_value(c), add(c, ", 0.0, 1.0)");
    else if (kind == 6 || kind == 7) add(c, " - "), one_value(c), add(c, ")");
    else if (kind == 8) add(c, ".xyz, "), one_value(c), add(c, ".zyx)) * 0.5");
    else if (kind == 9) add(c, ").xy * 0.5)");
    else add(c, ".%s)), ", letter(c)), one_value(c), add(c, ".xyz)");
    add(c, ";\n");
}
static void random_shader(uint32_t number, char *text, size_t size) {
    Chance c = {text, size, 0, number * 0x9e3779b1u + 12345};
    add(&c, "#version 460\n"
            "layout(location = 0) in vec4 color;\nlayout(location = 1) in vec4 normal;\nlayout(location = 2) in vec4 tangent;\n"
            "layout(location = 3) in vec4 across;\nlayout(location = 4) in vec4 world;\nlayout(location = 5) flat in ivec4 kind;\n"
            "layout(location = 0) out vec4 result;\nlayout(binding = 0) uniform sampler2D image;\n"
            "layout(std140, binding = 0) uniform Numbers { vec4 at[64]; } numbers;\n"
            "void main() {\nvec4 v0 = color, v1 = normal, v2 = world, v3 = across * 0.1;\n");
    for (uint32_t i = 14 + chance(&c, 14); i; --i) statement(&c, 3);
    add(&c, "result = vec4(fract(abs(v0.xyz + v1.yzx * 0.5 + v2.zxy * 0.25)), clamp(v3.w, 0.4, 0.9));\n}\n");
}
#endif
