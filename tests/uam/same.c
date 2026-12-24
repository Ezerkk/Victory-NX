/* SPDX-License-Identifier: GPL-2.0-or-later
 * Do the optimizations of Ounce2NX (shaders/uam/ounce2nx.patch) change what a shader answers? Each GLSL is compiled without
 * and with them, and the code of the video card is run here, one instruction at a time, for the same made-up inputs. The
 * numbers of a texture, of the memory and of an input come from where they are read. The codes of the instructions are
 * the ones of UAM's nv50_ir_emit_gm107.cpp. Neighbour pixels and precision are not of here: both sides are run alike.
 *
 * LIST: a file with a GLSL per line; the name starts with vs-, ps- or cs-, or is #NUMBER, one of random.h */
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../shaders/shaders.h"
#include "random.h"
#ifndef AFTER
#define AFTER SHADER_SINGLE
#endif
int shader_can_read(uint64_t a, uint64_t s) { (void)a; (void)s; return 0; }

enum { END, UNKNOWN, LONG, OUTS = 512, DEPTH = 64, STEPS = 1000000 };
typedef struct {
    uint32_t r[256], out[OUTS], wrote[OUTS], outs, seed;
    bool p[8], killed, carry;
    uint64_t strange; /* the instruction that is not known */
} State;
typedef struct { const uint64_t *code; size_t size; const uint8_t *constants; uint32_t constants_size; } Program;

static uint32_t mix(uint32_t a, uint32_t b) { a = (a ^ b) * 0x9e3779b1u; a ^= a >> 15; a *= 0x85ebca77u; return a ^ a >> 13; }
static float f(uint32_t x) { float v; memcpy(&v, &x, 4); return v; }
static uint32_t u(float x) { uint32_t v; memcpy(&v, &x, 4); return v; }
static uint32_t some(uint32_t h) { /* what shaders meet: mostly small numbers, some exact ones, sometimes a strange one */
    static const float exact[8] = {0, 1, -1, .5f, 2, -0.f, 255, 1e-3f};
    if (h % 8 == 0) return u(exact[h >> 8 & 7]);
    if (h % 509 == 1) return h & 512 ? 0x7fc00000 : 0x7f800000;
    return u((float)(h >> 8 & 0xffff) / 65536 * (h & 16 ? 1.f : 8.f) - (h & 32 ? 0 : 2));
}
static float flush(float v, bool on) { return on && fpclassify(v) == FP_SUBNORMAL ? copysignf(0, v) : v; }
static float mods(uint32_t v, bool abs, bool neg) { if (abs) v &= 0x7fffffff; return f(neg ? v ^ 0x80000000 : v); }
static float sat(float v, bool on) { return !on ? v : v > 0 ? v > 1 ? 1 : v : 0; }
static float product(float a, float b, bool zero_wins) { return zero_wins && (a == 0 || b == 0) ? 0 : a * b; }
static bool compare(double a, double b, int cc) { return cc >> (isnan(a) || isnan(b) ? 3 : a < b ? 0 : a == b ? 1 : 2) & 1; }
static bool logic(int op, bool a, bool b) { return op == 0 ? a && b : op == 1 ? a || b : a != b; }
static uint32_t whole(float v, bool sign, int round, bool any) {
    if (any) v = round == 0 ? rintf(v) : round == 1 ? floorf(v) : round == 2 ? ceilf(v) : truncf(v);
    if (isnan(v)) return 0;
    if (sign) return v >= 2147483648.f ? 0x7fffffff : v < -2147483648.f ? 0x80000000 : (uint32_t)(int32_t)v;
    return v >= 4294967296.f ? 0xffffffff : v <= 0 ? 0 : (uint32_t)v;
}
static uint32_t constant(const Program *g, State *s, int buffer, uint32_t at) {
    if (buffer == 1) { uint32_t v = 0; if (at + 4 <= g->constants_size) memcpy(&v, g->constants + at, 4); return v; }
    return some(mix(mix(s->seed, 77 + (uint32_t)buffer), at));
}
static void put(State *s, uint32_t place, uint32_t value) {
    uint32_t i = 0;
    while (i < s->outs && s->wrote[i] != place) ++i;
    if (i == OUTS) return;
    if (i == s->outs) ++s->outs;
    s->wrote[i] = place, s->out[i] = value;
}
#define BIT(n) ((unsigned)(x >> (n)) & 1)
#define FIELD(at, size) ((uint32_t)(x >> (at)) & ((1ull << (size)) - 1))
static int run(const Program *g, State *s) {
    struct { bool loop; size_t to; } stack[DEPTH];
    int depth = 0;
    size_t at = 0;
    for (int step = 0; step < STEPS; ++step) {
        if (at % 4 == 0) ++at;
        if (at >= g->size) return s->strange = 0, UNKNOWN;
        const uint64_t x = g->code[at++];
        const uint32_t top = (uint32_t)(x >> 48);
        s->r[255] = 0, s->p[7] = true;
        const bool mark = (top & 0xfff0) == 0xe290 || (top & 0xfff0) == 0xe2a0; /* SSY and PBK have no condition */
        if (!mark && s->p[FIELD(16, 3)] == BIT(19)) continue;
        uint32_t *const d = &s->r[FIELD(0, 8)];
        const uint32_t a = s->r[FIELD(8, 8)], c = s->r[FIELD(39, 8)], imm32 = FIELD(20, 32);
        const size_t target = (size_t)((int64_t)at + ((int32_t)(FIELD(20, 24) << 8) >> 8) / 8);
        /* The second operand, by the family: a register, a constant or a number */
        const uint32_t family = top >> 12, buffer = FIELD(34, 5);
        const bool number = family == 3, real_number = number && ((top & 0xfe00) == 0x3200 || (top & 0xfe00) == 0x3000 || (top & 0xfef0) == 0x36b0 ||
            (top & 0xfef0) == 0x36a0 || (top & 0xfef8) == 0x3858 || (top & 0xfef8) == 0x3868 || (top & 0xfef8) == 0x3860 || (top & 0xfef8) == 0x3890 || (top & 0xfef8) == 0x38b0);
        const uint32_t n = FIELD(20, 19), b = family == 5 ? s->r[FIELD(20, 8)] : family == 4 ? constant(g, s, (int)buffer, FIELD(20, 14) * 4) :
            real_number ? n << 12 | BIT(56) << 31 : n | (BIT(56) ? 0xfff80000u : 0);
        const uint32_t op = number ? (top & 0xfeff) | 0x4000 : top | 0x1000; /* the same for the three: 0x5... or 0x7... */
        const uint32_t kind = number ? ((top & 0xf800) == 0x3800 ? 0x5c00 | (top & 0xff) : (top & 0xfe00) == 0x3600 ? 0x5b00 | (top & 0xff) :
            (top & 0xfe00) == 0x3200 ? 0x5900 | (top & 0xff) : 0x5800 | (top & 0xff)) : family == 4 || family == 5 ? op : 0;
        const bool pr = s->p[FIELD(39, 3)] != BIT(42);
        const bool x_reg = (top & 0xffc0) == 0x5b00, x_number = (top & 0xfec0) == 0x3600, x_second = (top & 0xfe00) == 0x4e00, x_third = (top & 0xff80) == 0x5100;
        if (x_reg || x_number || x_second || x_third) { /* XMAD: 16 bits by 16 bits, and a sum */
            const bool in_card = x_second || x_third;
            const uint32_t v = x_number ? FIELD(20, 16) : x_third ? c : b, w = x_third ? constant(g, s, (int)buffer, FIELD(20, 14) * 4) : c;
            const bool high = !x_number && BIT(in_card ? 52 : 35);
            const uint32_t m = BIT(53) ? a >> 16 : a & 0xffff, k = high ? v >> 16 : v & 0xffff, mode = FIELD(50, in_card ? 2 : 3);
            uint32_t product = (BIT(48) ? (uint32_t)(int16_t)m : m) * (BIT(49) ? (uint32_t)(int16_t)k : k);
            if (mode == 3 || BIT(47) || BIT(in_card ? 54 : 38)) return s->strange = x, UNKNOWN;
            if (!x_third && BIT(in_card ? 55 : 36)) product <<= 16;
            product += mode == 1 ? w & 0xffff : mode == 2 ? w >> 16 : mode == 4 ? w + (v << 16) : w;
            *d = !x_third && BIT(in_card ? 56 : 37) ? (product & 0xffff) | v << 16 : product;
            continue;
        }
        if (kind) switch (kind >> 8) {
        case 0x59: case 0x51: { /* FFMA; 51: the constant is the third one */
            const bool third = (top >> 8) == 0x51;
            const float m1 = f(third ? c : b) * (BIT(48) ? -1.f : 1.f), m2 = mods(third ? constant(g, s, (int)buffer, FIELD(20, 14) * 4) : c, false, BIT(49));
            const int z = FIELD(53, 2);
            const float ax = flush(f(a), z == 1), bx = flush(m1, z == 1), cx = flush(m2, z == 1);
            *d = u(sat(flush(z == 2 && (ax == 0 || bx == 0) ? cx : fmaf(ax, bx, cx), z == 1), BIT(50)));
            continue; }
        case 0x58: { /* FSET */
            const bool on = logic(FIELD(45, 2), compare(mods(a, BIT(54), BIT(43)), mods(b, BIT(44), BIT(53)), FIELD(48, 4)), pr);
            *d = !on ? 0 : BIT(52) ? u(1) : ~0u;
            continue; }
        case 0x5b:
            if ((kind & 0xf0) == 0xb0) { /* FSETP */
                const bool on = compare(mods(a, BIT(7), BIT(43)), mods(b, BIT(44), BIT(6)), FIELD(48, 4));
                s->p[FIELD(3, 3)] = logic(FIELD(45, 2), on, pr), s->p[FIELD(0, 3)] = logic(FIELD(45, 2), !on, pr);
                continue;
            }
            if ((kind & 0xf0) == 0x60 || (kind & 0xf0) == 0x50) { /* ISETP, ISET */
                if (BIT(43)) break;
                const bool on = BIT(48) ? compare((int32_t)a, (int32_t)b, FIELD(49, 3)) : compare(a, b, FIELD(49, 3));
                const bool yes = logic(FIELD(45, 2), on, pr);
                if ((kind & 0xf0) == 0x50) *d = !yes ? 0 : BIT(44) ? u(1) : ~0u;
                else s->p[FIELD(3, 3)] = yes, s->p[FIELD(0, 3)] = logic(FIELD(45, 2), !on, pr);
                continue;
            }
            if ((kind & 0xf0) == 0xa0) { *d = compare(f(c), 0, FIELD(48, 4)) ? a : b; continue; } /* FCMP */
            break;
        case 0x5c: switch (kind & 0xf8) {
            case 0x68: { const int z = FIELD(44, 2), power = FIELD(41, 3); /* 1 to 3: divided by 2, 4 or 8; 4 to 6: times 8, 4 or 2 */
                *d = u(sat(flush(product(flush(f(a), z == 1), flush(f(b), z == 1), z == 2) * ldexpf(BIT(48) ? -1.f : 1.f, power > 3 ? 7 - power : -power), z == 1), BIT(50))); continue; }
            case 0x58: *d = u(sat(flush(flush(mods(a, BIT(46), BIT(48)), BIT(44)) + flush(mods(b, BIT(49), BIT(45)), BIT(44)), BIT(44)), BIT(50))); continue;
            case 0x60: { const float v = flush(mods(a, BIT(46), BIT(48)), BIT(44)), w = flush(mods(b, BIT(49), BIT(45)), BIT(44));
                *d = u(pr ? fminf(v, w) + 0 : fmaxf(v, w) + 0); continue; } /* + 0: which zero is not said */
            case 0x90: *d = u(mods(b, BIT(49), BIT(45))); continue; /* RRO: goes before a sine or a power */
            case 0x98: *d = b; continue;
            case 0xa0: *d = pr ? a : b; continue;
            case 0xb0: *d = whole(flush(mods(b, BIT(49), BIT(45)), BIT(44)), BIT(12), FIELD(39, 2), true); if (FIELD(8, 4) != 10) break; continue;
            case 0xb8: { if (FIELD(8, 5) != 10) break; double v = BIT(13) ? (double)(int32_t)b : b; if (BIT(49)) v = fabs(v); *d = u((float)(BIT(45) ? -v : v)); continue; }
            case 0xa8: { if (FIELD(8, 4) != 10) break; float v = flush(mods(b, BIT(49), BIT(45)), BIT(44)); const int k = FIELD(39, 2);
                if (BIT(42)) v = k == 0 ? rintf(v) : k == 1 ? floorf(v) : k == 2 ? ceilf(v) : truncf(v);
                *d = u(sat(v, BIT(50))); continue; }
            case 0x10: case 0x14: { if (BIT(50)) break; /* with what is carried from another sum */
                const bool both = BIT(49) && BIT(48);
                const uint64_t sum = (uint64_t)(BIT(49) ? both ? -a : ~a : a) + (BIT(48) ? both ? -b : ~b : b) + (BIT(43) ? s->carry : BIT(49) || BIT(48));
                if (BIT(47)) s->carry = sum >> 32 & 1;
                *d = (uint32_t)sum; continue; }
            case 0x18: if (BIT(47)) break; { const uint32_t v = a << FIELD(39, 5); *d = (BIT(49) ? -v : v) + (BIT(48) ? -b : b) + (BIT(49) && BIT(48)); continue; }
            case 0x40: { if (BIT(47) || BIT(43)) break; const uint32_t v = BIT(39) ? ~a : a, w = BIT(40) ? ~b : b;
                const int k = FIELD(41, 2); *d = k == 0 ? v & w : k == 1 ? v | w : k == 2 ? v ^ w : w; continue; }
            case 0x48: if (BIT(47) || BIT(43)) break; { const uint32_t k = BIT(39) ? b & 31 : b; *d = k > 31 ? 0 : a << k; continue; }
            case 0x28: if (BIT(47) || BIT(44)) break; { uint32_t k = BIT(39) ? b & 31 : b; if (BIT(48)) *d = (uint32_t)((int32_t)a >> (k > 31 ? 31 : k)); else *d = k > 31 ? 0 : a >> k; continue; }
            case 0x00: if (BIT(47) || BIT(40)) break; { const uint32_t from = b & 255, count = b >> 8 & 255; uint32_t v = from > 31 ? 0 : a >> from;
                if (count < 32) { v &= (1u << count) - 1; if (BIT(48) && count && v >> (count - 1) & 1) v |= ~0u << count; } *d = v; continue; }
            }
            break;
        case 0x50:
            if ((kind & 0xf8) == 0x80 && FIELD(20, 4) < 9) { /* MUFU */
                const float v = mods(a, BIT(46), BIT(48));
                switch (FIELD(20, 4)) {
                case 0: *d = u(sat(cosf(v), BIT(50))); continue;
                case 1: *d = u(sat(sinf(v), BIT(50))); continue;
                case 2: *d = u(sat(exp2f(v), BIT(50))); continue;
                case 3: *d = u(sat(log2f(v), BIT(50))); continue;
                case 4: *d = u(sat(1 / v, BIT(50))); continue;
                case 5: *d = u(sat(1 / sqrtf(v), BIT(50))); continue;
                case 8: *d = u(sat(sqrtf(v), BIT(50))); continue;
                }
            }
            if ((kind & 0xf8) == 0xb0) continue; /* NOP */
            break;
        }
        const uint32_t byte = top >> 8;
        if ((top & 0xfff0) == 0x0100) { *d = imm32; continue; }
        if (byte >> 2 == 2) { *d = u(flush(flush(mods(a, BIT(54), BIT(56)), BIT(55)) + flush(mods(imm32, BIT(57), BIT(53)), BIT(55)), BIT(55))); continue; }
        if (byte >> 2 == 3) { /* FFMA with a number of 32 bits; the sum is with what is there */
            const int z = FIELD(53, 2);
            const float v = flush(f(a) * (BIT(56) ? -1.f : 1.f), z == 1), w = flush(f(imm32), z == 1), plus = flush(mods(*d, false, BIT(57)), z == 1);
            *d = u(sat(flush(z == 2 && (v == 0 || w == 0) ? plus : fmaf(v, w, plus), z == 1), BIT(55)));
            continue;
        }
        if (byte == 0x1e) { const int z = FIELD(53, 2); *d = u(sat(flush(product(flush(f(a), z == 1), flush(f(imm32), z == 1), z == 2), z == 1), BIT(55))); continue; }
        if (byte >> 1 == 0x0e && !BIT(52) && !BIT(53) && !BIT(54)) { *d = (BIT(56) ? -a : a) + imm32; continue; }
        if (byte >> 2 == 1 && !BIT(57)) { const uint32_t v = BIT(55) ? ~a : a, w = BIT(56) ? ~imm32 : imm32; const int k = FIELD(53, 2); *d = k == 0 ? v & w : k == 1 ? v | w : k == 2 ? v ^ w : w; continue; }
        if (byte == 0xe0) { /* IPA */
            const uint32_t place = FIELD(28, 10), w = FIELD(20, 8);
            if (BIT(38) || FIELD(52, 2) == 2) return s->strange = x, UNKNOWN;
            const float v = place == 0x7c ? 1 + (float)(s->seed % 7) / 8 : f(some(mix(s->seed, place)));
            *d = place == 0x3fc ? (s->seed & 1 ? ~0u : 0) : u(sat(w == 255 ? v : v * f(s->r[w]), BIT(51)));
            continue;
        }
        if ((top & 0xfff8) == 0xef90) { /* LDC */
            const int words = FIELD(48, 3) == 4 ? 1 : FIELD(48, 3) == 5 ? 2 : FIELD(48, 3) == 6 ? 4 : 0;
            if (!words) return s->strange = x, UNKNOWN;
            const uint32_t from = a + (uint32_t)(int16_t)FIELD(20, 16);
            for (int i = 0; i < words; ++i) d[i] = constant(g, s, (int)FIELD(36, 5), from + 4 * (uint32_t)i);
            continue;
        }
        if (byte >> 5 == 4 || byte >> 5 == 5) { /* LD, ST */
            const int words = FIELD(53, 3) == 4 ? 1 : FIELD(53, 3) == 5 ? 2 : FIELD(53, 3) == 6 ? 4 : 0;
            if (!words) return s->strange = x, UNKNOWN;
            const uint32_t from = mix(s->r[FIELD(8, 8) + 1 < 255 ? FIELD(8, 8) + 1 : 255], 3) + a + imm32;
            for (int i = 0; i < words; ++i)
                if (byte >> 5 == 5) put(s, from + 4 * (uint32_t)i, d[i]);
                else d[i] = some(mix(s->seed, from + 4 * (uint32_t)i));
            continue;
        }
        if ((top & 0xfff8) == 0xefd8 || (top & 0xfff8) == 0xeff0) { /* ALD, AST */
            for (uint32_t i = 0; i <= FIELD(47, 2); ++i) {
                const uint32_t place = a + FIELD(20, 10) + 4 * i;
                if ((top & 0xfff8) == 0xeff0) put(s, place, d[i]);
                else d[i] = place == 0x2f8 || place == 0x2fc ? s->seed % 64 : some(mix(s->seed, place));
            }
            continue;
        }
        if ((top & 0xfc38) == 0xc038) { /* TEX: a number for each channel, of all that it is given */
            const uint32_t many = (FIELD(29, 2) == 3 ? 3 : FIELD(29, 2) + 1) + BIT(28), more = (FIELD(55, 2) > 1) + BIT(54) + BIT(50);
            uint32_t h = mix(s->seed, FIELD(36, 13) | FIELD(28, 3) << 16 | FIELD(50, 1) << 20 | FIELD(54, 3) << 21);
            for (uint32_t i = 0; i < many; ++i) h = mix(h, u(f(s->r[FIELD(8, 8) + i]) + 0.f));
            for (uint32_t i = 0; i < more; ++i) h = mix(h, u(f(s->r[FIELD(20, 8) + i]) + 0.f));
            for (int i = 0, k = 0; i < 4; ++i) if (FIELD(31, 4) >> i & 1) d[k++] = u((float)(mix(h, (uint32_t)i) >> 16) / 65536);
            continue;
        }
        if ((top & 0xfff8) == 0xf0c8) { *d = some(mix(s->seed, 5000 + FIELD(20, 8))) & 0xff; continue; }
        if ((top & 0xfff0) == 0xe300) return END;
        if ((top & 0xfff0) == 0xe330) return s->killed = true, END;
        if ((top & 0xfff0) == 0xe240) { at = target; continue; }
        if (mark) {
            if (depth == DEPTH) return s->strange = x, UNKNOWN;
            stack[depth].loop = (top & 0xfff0) == 0xe2a0, stack[depth++].to = target;
            continue;
        }
        if ((top & 0xfff8) == 0xf0f8 || (top & 0xfff0) == 0xe340) {
            const bool loop = (top & 0xfff0) == 0xe340;
            while (depth && stack[depth - 1].loop != loop) --depth;
            if (!depth) return s->strange = x, UNKNOWN;
            at = stack[--depth].to;
            continue;
        }
        if ((top & 0xfff0) == 0xf0f0) continue; /* DEPBAR */
        return s->strange = x, UNKNOWN;
    }
    return LONG;
}

static char text[1 << 20], messages[1 << 20];
static void *compile(const char *name, int stage, const char *mark, Program *g, const uint8_t **header) {
    FILE *file = *name == '#' ? NULL : fopen(name, "rb");
    size_t size = file ? fread(text, 1, sizeof text - 64, file) : 0;
    if (file) fclose(file);
    else if (*name == '#') random_shader((uint32_t)atoi(name + 1), text, sizeof text - 64), size = strlen(text);
    else return NULL;
    snprintf(text + size, 64, "\n%s", mark);
    uint8_t *module = shader_compile(text, stage, &size, messages, sizeof messages);
    if (!module) return NULL;
    const uint32_t *h = (const uint32_t *)module, *p = (const uint32_t *)(module + h[4]);
    const uint32_t start = stage == SHADER_COMPUTE ? 0 : 0x80;
    *header = module + h[2] + start - 0x50;
    *g = (Program){(const uint64_t *)(module + h[2] + start), (h[3] - start) / 8, module + h[2] + p[3], p[4]};
    return module;
}
static bool same(uint32_t a, uint32_t b, bool close) {
    const float v = f(a), w = f(b);
    if (a == b || (isnan(v) && isnan(w)) || (v == 0 && w == 0)) return true;
    return close && fabsf(v - w) <= 1e-3f * fmaxf(1e-3f, fmaxf(fabsf(v), fabsf(w)));
}
/* same LIST [PIXELS [ANOTHER]]: with ANOTHER, that shader takes the place of each one after the optimizations, to see that a
 * different answer is noticed */
int main(int count, char **arguments) {
    static State one, other;
    char name[1024];
    const int pixels = count > 2 ? atoi(arguments[2]) : 64;
    FILE *list = count > 1 ? fopen(arguments[1], "r") : NULL;
    int shaders = 0, wrong = 0, unknown = 0, slow = 0, killed = 0, near_ones = 0, answers = 0;
    while (list && fgets(name, sizeof name, list)) {
        name[strcspn(name, "\r\n")] = 0;
        const char *base = strrchr(name, '/');
        base = base ? base + 1 : name;
        const int stage = *base == 'v' ? SHADER_VERTEX : *base == 'p' || *base == '#' ? SHADER_PIXEL : SHADER_COMPUTE;
        Program before, after;
        const uint8_t *header, *header_after;
        void *const a = compile(name, stage, SHADER_PLAIN, &before, &header), *const b = compile(count > 3 ? arguments[3] : name, stage, AFTER, &after, &header_after);
        if (!a || !b) { printf("%s: não compila: %.200s\n", base, messages); return 1; }
        ++shaders;
        bool bad = false, strange = false, late = false, rounded = false;
        for (int i = 0; i < pixels && !bad && !strange; ++i) {
            memset(&one, 0, sizeof one), memset(&other, 0, sizeof other);
            one.seed = other.seed = mix(12345, (uint32_t)i);
            const int first = run(&before, &one), second = run(&after, &other);
            if (first == UNKNOWN || second == UNKNOWN) { printf("%s: instrução %016llx\n", base, (unsigned long long)(first == UNKNOWN ? one : other).strange); strange = true; continue; }
            if (first == LONG || second == LONG) { late = true; bad = first != second; continue; }
            killed += one.killed;
            if (one.killed != other.killed) { bad = true; continue; }
            if (one.killed) continue;
            if (stage == SHADER_PIXEL) {
                const uint32_t *w = (const uint32_t *)header, *v = (const uint32_t *)header_after;
                bad = w[18] != v[18] || w[19] != v[19];
                uint32_t registers = 0;
                for (uint32_t m = w[18]; m; m >>= 4) registers += 4;
                registers += (w[19] & 1) + (w[19] >> 1 & 1);
                for (uint32_t k = 0; k < registers; ++k, ++answers) {
                    if (!same(one.r[k], other.r[k], true)) bad = true;
                    else rounded |= !same(one.r[k], other.r[k], false);
                }
            } else {
                bad = one.outs != other.outs;
                for (uint32_t k = 0; k < one.outs && !bad; ++k, ++answers) {
                    uint32_t j = 0;
                    while (j < other.outs && other.wrote[j] != one.wrote[k]) ++j;
                    if (j == other.outs || !same(one.out[k], other.out[j], true)) bad = true;
                    else rounded |= !same(one.out[k], other.out[j], false);
                }
            }
            if (bad) printf("%s: outra resposta no ponto %d\n", base, i);
        }
        wrong += bad, unknown += strange, slow += late, near_ones += rounded;
        free(a), free(b);
    }
    printf("shaders com e sem as otimizações: %d, %d respostas; %d com outra resposta, %d só arredondados, %d com instrução desconhecida, %d longos; %d pontos sem cor\n",
           shaders, answers, wrong, near_ones, unknown, slow, killed);
    return !shaders || wrong || unknown;
}
