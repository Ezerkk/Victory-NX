/* SPDX-License-Identifier: GPL-2.0-or-later
 * Draws asked with the registers of the PS4's video card, as a game does, with the shaders of tests/shaders. What comes out
 * of video/draw.cpp is compared, pixel by pixel. */
#include "../tests/shaders/test_shaders.h"
#include "../tests/check.h"
#include "video.h"
#include <dirent.h>
#include <malloc.h>
#include <math.h>
#include <pthread.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>
#include <unistd.h>
#include <sys/stat.h>

void test_note(const char *format, ...) __attribute__((format(printf, 1, 2)));
enum { SIDE = 64, PLAIN = 4, PICTURE = 5, LIGHT = 6, HALF = 7, BONES = 8, FIRST = 0x1000000, SECOND = 0x2000000, THIRD = 0x3000000, FOURTH = 0x4000000, DEPTH = 0x5000000, TABLE = 0x6000000, FIFTH = 0x7000000 }; /* surfaces: only names */
enum { TRIANGLES = 4, FAN = 5, STRIP = 6, RECTANGLES = 17, QUADS = 19 };
static uint8_t *memory, pixels[SIDE * SIDE * 4];
static uint32_t *r;
static char problem[160], said[160], problems[900];
static jmp_buf failed;
enum { PLAIN_PASSES = VIDEO_WAYS + 1, PASSES = PLAIN_PASSES + 2 }; /* one for each way of drawing, one with each draw alone, and with 2 and 1.5 times the size */
static double milliseconds[PASSES];
static unsigned compiled[PASSES], translated[PASSES], unlike;
static double making[2][VIDEO_MAKINGS]; /* ms, in the first pass and in the second */
static double measured_fill[2]; /* and to clear 4096x4096 with the draw of a rectangle, 24 times: as any other, and at once */
static double measured[3][VIDEO_WAYS]; /* ms of the video card by frame, of a scene, of a shadow and of layers of smoke; in each way */

static _Noreturn void __attribute__((format(printf, 1, 2))) fail(const char *format, ...) {
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(problem, sizeof problem, format, arguments);
    va_end(arguments);
    longjmp(failed, 1);
}
static bool quiet;
static void say(const char *text) { if (!*said && !quiet) snprintf(said, sizeof said, "%s", text); }

static void real(uint32_t at, float value) { memcpy(r + at, &value, 4); }
static bool larger; /* the surfaces have more pixels than what is asked: a texture that is smoothed would have other colors */
static void viewport(float height) { /* height: negative, up is up */
    const float values[6] = {SIDE / 2, SIDE / 2, height / 2, SIDE / 2, 1, 0}; /* scale and offset of x, y and z */
    memcpy(r + 0xa10f, values, sizeof values);
}
/* A draw on a surface of 64x64 and RGBA of 8 bits, with everything else as simple as it can be */
static void begin(int pixel, uint32_t surface, uint32_t primitive) {
    r = test_shader_draw(pixel);
    if (larger && pixel != PLAIN) r[TEST_PIXEL_DATA + 10] = 0; /* the nearest */
    r[0xa08e] = r[0xa08f] = 15;
    r[0xa00d] = r[0xa091] = r[0xa095] = SIDE | SIDE << 16;
    r[0xa202] = 1 << 4;          /* colors are written */
    r[0xa204] = 1 << 19;         /* depth from 0 to w */
    r[0xa206] = 0x43f;           /* the whole viewport */
    r[0xa318] = surface >> 8;
    r[0xa319] = SIDE / 8 - 1;
    r[0xa31a] = SIDE * SIDE / 64 - 1;
    r[0xa31c] = 10 << 2;
    r[0xc242] = primitive;
    viewport(-SIDE);
}
/* Where each corner is, in pixels of the surface; and its color */
static void corners(int count, const float (*at)[2], const float *color) {
    float *to = (float *)(memory + TEST_CORNERS);
    for (int i = 0; i < count; ++i) {
        memcpy(to + 6 * i, at[i], 8);
        memcpy(to + 6 * i + 2, color, 16);
    }
    memcpy(memory + TEST_CONSTANTS, (const float[]){2.0f / SIDE, -2.0f / SIDE, -1, 1}, 16);
}
static void draw(uint32_t count) { video_draw(r, &(VideoDraw){count, 1, 0, 0}); }
static void look(uint32_t surface) { /* what is there, at the end of the frame */
    const size_t size = video_read(surface, pixels, sizeof pixels);
    if (size != sizeof pixels) fail("%s: a superfície tem %zu bytes; %s", test_shaders[PLAIN].name, size, said);
    video_present(surface, SIDE, SIDE, 0);
}
static void same(const char *what, int x, int y, const uint8_t *wanted) {
    const uint8_t *got = pixels + 4 * (y * SIDE + x);
    for (int i = 0; i < 4; ++i)
        if (abs(got[i] - wanted[i]) > 1)
            fail("%s: ponto %d,%d = %02x%02x%02x%02x, esperado %02x%02x%02x%02x %s", what, x, y, got[0], got[1], got[2], got[3], wanted[0],
                 wanted[1], wanted[2], wanted[3], said);
}
#define EACH(what, ...) do { for (int y = 0; y < SIDE; ++y) for (int x = 0; x < SIDE; ++x) same(what, x, y, __VA_ARGS__); } while (0)
static const uint8_t nothing[4], red[4] = {255, 0, 0, 255}, blue[4] = {0, 0, 255, 255}, green[4] = {0, 255, 0, 255};
static const float red_color[4] = {1, 0, 0, 1}, green_color[4] = {0, 1, 0, 1};
static const float whole[4][2] = {{0, 0}, {SIDE, 0}, {0, SIDE}, {SIDE, SIDE}}, left[4][2] = {{0, 0}, {SIDE / 2, 0}, {0, SIDE}, {SIDE / 2, SIDE}};

static void texel(int x, int y, uint8_t *to) {
    const uint8_t color[4] = {(uint8_t)(x * 17), (uint8_t)(y * 17), (x ^ y) & 1 ? 255 : 0, (x / 4 + y / 4) & 1 ? 255 : 0};
    memcpy(to, color, 4);
}
/* Positions are also where in the texture: 16 turns of it would fit in one pixel, so the constants put them apart */
static void picture_corners(float across, float down) {
    float *to = (float *)(memory + TEST_CORNERS);
    const float at[3][2] = {{0, 0}, {across, 0}, {0, down}};
    for (int i = 0; i < 3; ++i) memcpy(to + 6 * i, (const float[]){at[i][0], at[i][1], 1, 1, 1, 1}, 24);
    memcpy(memory + TEST_CONSTANTS, (const float[]){2 / across, -2 / down, -1, 1}, 16);
}
static void picture_on(uint32_t surface) { /* a new one: what is clear in the picture is not written */
    for (int i = 0; i < 256; ++i) texel(i % 16, i / 16, memory + TEST_PICTURE + 4 * i);
    begin(PICTURE, surface, RECTANGLES);
    picture_corners(SIDE / 16, SIDE / 16);
    draw(3);
    look(surface);
    for (int y = 0; y < SIDE; ++y)
        for (int x = 0; x < SIDE; ++x) {
            uint8_t wanted[4];
            texel(x & 15, y & 15, wanted);
            same("textura num retângulo", x, y, wanted[3] ? wanted : nothing);
        }
}
static void test_picture(void) { picture_on(FIRST); }
/* The same places with a texture of blocks, in the tiles of the PS4 */
static void blocks_of(const char *what, int across, int down) { /* how many blocks */
    uint64_t *blocks = (uint64_t *)(memory + TEST_FREE);
    memset(blocks, 0, 1024);
    for (int i = 0; i < across * down; ++i) {
        const int x = i % across, y = i / across;
        const int place = (x & 1) | (y & 1) << 1 | (x >> 1 & 1) << 2 | (y >> 1 & 1) << 3 | (x >> 2 & 1) << 4 | (y >> 2 & 1) << 5 | (x >> 3) << 6;
        const uint64_t color = (uint64_t)(x * 32 / across) << 11 | (uint64_t)(y * 32 / down);
        blocks[place] = color | color << 16;
    }
    begin(PICTURE, SECOND, TRIANGLES);
    const uint64_t at = ((uintptr_t)memory + TEST_FREE) >> 8;
    const uint32_t words[5] = {(uint32_t)at, (uint32_t)(at >> 32) | 35 << 20, (uint32_t)(4 * across - 1) | (uint32_t)(4 * down - 1) << 14, 4 | 5 << 3 | 6 << 6 | 7 << 9 | 13 << 20 | 9u << 28, (uint32_t)(4 * across - 1) << 13};
    memcpy(r + TEST_PIXEL_DATA, words, sizeof words);
    r[TEST_PIXEL_DATA + 10] = 0; /* the nearest */
    picture_corners(2.0f * SIDE / (4 * across), 2.0f * SIDE / (4 * down)); /* a triangle that covers it all, twice as large */
    memcpy(memory + TEST_CONSTANTS, (const float[]){2.0f * 4 * across / SIDE, -2.0f * 4 * down / SIDE, -1, 1}, 16);
    draw(3);
    look(SECOND);
    for (int y = 0; y < SIDE; ++y)
        for (int x = 0; x < SIDE; ++x) {
            const int r5 = x / 4 % across * 32 / across, b5 = y / 4 % down * 32 / down;
            same(what, x, y, (const uint8_t[]){(uint8_t)(r5 << 3 | r5 >> 2), 0, (uint8_t)(b5 << 3 | b5 >> 2), 255});
        }
}
static void test_blocks(void) {
    blocks_of("textura de blocos", 4, 4);
    blocks_of("textura de blocos baixa", 16, 8); /* deko3d alone would store it in another way than the one the card reads */
}
/* The sampler asks for a texture that does not say so to be read as sRGB: by the video card, or, for the last one (only red),
 * in the shader. Then the same pixels without it, and from what was drawn. */
static uint8_t from_srgb(int value) {
    const double v = value / 255.0;
    return (uint8_t)lround(255 * (v <= 0.04045 ? v / 12.92 : pow((v + 0.055) / 1.055, 2.4)));
}
static void shades(uint32_t surface, uint32_t at, uint32_t pitch, uint32_t mode, uint32_t format, int degamma) {
    begin(PICTURE, surface, RECTANGLES);
    const uint64_t place = at ? at >> 8 : ((uintptr_t)memory + TEST_FREE) >> 8;
    const uint32_t words[5] = {(uint32_t)place, (uint32_t)(place >> 32) | format << 20, 15 | 15 << 14, 4 | 5 << 3 | 6 << 6 | (format == 1 ? 1 : 7) << 9 | mode << 20 | 9u << 28, (pitch - 1) << 13};
    memcpy(r + TEST_PIXEL_DATA, words, sizeof words);
    r[TEST_PIXEL_DATA + 8] |= (uint32_t)degamma << 20;
    r[TEST_PIXEL_DATA + 10] = 0; /* the nearest */
    picture_corners(SIDE / 16, SIDE / 16);
    draw(3);
    look(surface);
}
static void test_gamma(void) {
    enum { SHADES = 0xf000000, DRAWN = 0xf100000, ALONE = 0xf200000 };
    uint8_t *const to = memory + TEST_FREE;
    for (int i = 0; i < 256; ++i) memcpy(to + 4 * i, (const uint8_t[]){(uint8_t)i, (uint8_t)(255 - i), (uint8_t)(i * 7), (uint8_t)(128 + i / 2)}, 4);
#define SHADE() ((y & 15) * 16 + (x & 15))
    shades(SHADES, 0, 16, 8, 10, 1);
    EACH("textura lida como sRGB", (const uint8_t[]){from_srgb(SHADE()), from_srgb(255 - SHADE()), from_srgb((uint8_t)(SHADE() * 7)), (uint8_t)(128 + SHADE() / 2)});
    shades(SHADES, 0, 16, 8, 10, 0);
    EACH("a mesma textura sem sRGB", (const uint8_t[]){(uint8_t)SHADE(), (uint8_t)(255 - SHADE()), (uint8_t)(SHADE() * 7), (uint8_t)(128 + SHADE() / 2)});
    shades(DRAWN, SHADES, SIDE, 14, 10, 1);
    EACH("superfície lida como sRGB", (const uint8_t[]){from_srgb(SHADE()), from_srgb(255 - SHADE()), from_srgb((uint8_t)(SHADE() * 7)), (uint8_t)(128 + SHADE() / 2)});
    for (int i = 0; i < 256; ++i) to[i / 16 * 64 + i % 16] = (uint8_t)i; /* linear rows have at least 64 bytes */
    shades(ALONE, 0, 64, 8, 1, 1); /* not SHADES: who read 16x16 of it left it with that size */
    EACH("textura lida como sRGB pelo shader", (const uint8_t[]){from_srgb(SHADE()), 0, 0, 255});
#undef SHADE
}
/* A picture of a film where only one point is another, one that is not among those looked at: who made it says it is new */
static void test_changed(void) {
    enum { FILM = 0xf400000 };
    uint8_t *const to = memory + TEST_FREE;
    for (int i = 0; i < 16 * 64; ++i) memcpy(to + 4 * i, blue, 4);
    for (int turn = 0; turn < 4; ++turn) {
        const uint8_t *const color = turn & 1 ? red : turn ? green : blue;
        memcpy(to + 4 * (64 + 2), color, 4);
        video_changed((uintptr_t)to, 16 * 64 * 4);
        shades(FILM, 0, 64, 8, 10, 0);
        EACH("quadro novo no mesmo lugar", (x & 15) == 2 && (y & 15) == 1 ? color : blue);
    }
}
/* Four corners with indices, and half of a color over another */
static void test_mixing(void) {
    static const uint16_t order[] = {0, 1, 3, 2};
    memcpy(memory + TEST_FREE, order, sizeof order);
    begin(PLAIN, FIRST, QUADS);
    corners(4, whole, green_color);
    video_draw(r, &(VideoDraw){4, 1, 2, (uintptr_t)memory + TEST_FREE});
    look(FIRST);
    EACH("quadrado com índices", green);
    begin(PLAIN, FIRST, STRIP);
    r[0xa1e0] = 4 | 5 << 8 | 1u << 30; /* what comes by its alpha, what is there by the rest */
    corners(4, left, (const float[]){1, 0, 0, 0.5f});
    draw(4);
    look(FIRST);
    EACH("mistura de cores", x < SIDE / 2 ? (const uint8_t[]){128, 128, 0, 191} : green);
}
/* Depth, and the part of the surface that may be written */
static void test_depth(void) {
    static const float blue_color[4] = {0, 0, 1, 1};
    for (int pass = 0; pass < 3; ++pass) {
        begin(PLAIN, THIRD, STRIP);
        r[0xa010] = 3; /* floats */
        r[0xa012] = r[0xa014] = DEPTH >> 8;
        r[0xa016] = (SIDE / 8 - 1) | (SIDE / 8 - 1) << 11;
        r[0xa017] = SIDE * SIDE / 64 - 1;
        r[0xa200] = 1 << 1 | 1 << 2 | 1 << 4; /* what is nearer */
        real(0xa113, 0);
        real(0xa114, pass ? 0.5f : 0.25f);
        if (pass == 1) r[0xa095] = SIDE | SIDE / 2 << 16, r[0xa292] = 2;
        if (pass == 2) r[0xa204] = 0, real(0xa113, 0.5f); /* from -w to w: 0 is the middle, as far as the green */
        corners(4, pass ? whole : left, pass == 2 ? blue_color : pass ? green_color : red_color);
        draw(4);
        look(THIRD); /* the corners may only change after the frame that uses them */
    }
    EACH("profundidade e recorte", x < SIDE / 2 ? red : y < SIDE / 2 ? green : blue);
}
/* Only depth, with a shader that gives colors that no one writes: one that leaves points out still does it, and one that
 * lets all through is not used. Then green goes behind, where nothing is in front. */
static uint64_t unshaded(void) { VideoStats stats; video_stats(&stats); return stats.unshaded; }
static void in_front(int pixel, uint32_t surface, uint32_t depth, uint32_t primitive, float z) {
    begin(pixel, surface, primitive);
    r[0xa010] = 3;
    r[0xa012] = r[0xa014] = depth >> 8;
    r[0xa016] = (SIDE / 8 - 1) | (SIDE / 8 - 1) << 11;
    r[0xa017] = SIDE * SIDE / 64 - 1;
    r[0xa200] = 1 << 1 | 1 << 2 | 1 << 4;
    real(0xa113, 0);
    real(0xa114, z);
}
static void test_only_depth(void) {
    enum { SEEN = 0xb000000, HIDES = 0xc000000, APART = 0x100000 };
    for (int plain = 0; plain < 2; ++plain) {
        const uint32_t surface = SEEN + plain * APART, depth = HIDES + plain * APART;
        const uint64_t before = unshaded();
        in_front(plain ? PLAIN : PICTURE, surface, depth, plain ? STRIP : RECTANGLES, 0.25f);
        r[0xa08e] = 0;
        if (plain) corners(4, left, red_color);
        else {
            for (int i = 0; i < 256; ++i) texel(i % 16, i / 16, memory + TEST_PICTURE + 4 * i);
            picture_corners(SIDE / 16, SIDE / 16);
        }
        draw(plain ? 4 : 3);
        video_present(surface, SIDE, SIDE, 0);
        if (unshaded() - before != (uint64_t)plain) fail("só profundidade: %llu shaders tirados, esperado %d", (unsigned long long)(unshaded() - before), plain);
        in_front(PLAIN, surface, depth, STRIP, 0.5f);
        corners(4, whole, green_color);
        draw(4);
        look(surface);
        for (int y = 0; y < SIDE; ++y)
            for (int x = 0; x < SIDE; ++x) {
                uint8_t color[4];
                texel(x & 15, y & 15, color);
                same(plain ? "só profundidade" : "só profundidade, com buracos", x, y, (plain ? x < SIDE / 2 : color[3]) ? nothing : green);
            }
    }
}
/* A mask in the stencil: the left half is marked without color, and blue only goes where the mark is */
static void test_stencil(void) {
    static const float blue_color[4] = {0, 0, 1, 1};
    for (int pass = 0; pass < 3; ++pass) {
        begin(PLAIN, THIRD, STRIP);
        r[0xa010] = 3; /* depth in floats, and a stencil of 8 bits next to it */
        r[0xa011] = 1;
        r[0xa012] = r[0xa014] = DEPTH >> 8;
        r[0xa013] = r[0xa015] = (DEPTH + 0x100000) >> 8;
        r[0xa016] = (SIDE / 8 - 1) | (SIDE / 8 - 1) << 11;
        r[0xa017] = SIDE * SIDE / 64 - 1;
        if (pass == 1) {
            r[0xa08e] = 0;                       /* no color */
            r[0xa200] = 1 | 7u << 8;             /* the stencil, always */
            r[0xa10b] = 3 << 4;                  /* what passes takes the value of the test */
            r[0xa10c] = 1 | 0xff << 8 | 0xffu << 16 | 1u << 24;
        }
        if (pass == 2) {
            r[0xa200] = 1 | 2u << 8;             /* only where the stencil is equal */
            r[0xa10c] = 1 | 0xff << 8;           /* and it is not written */
        }
        corners(4, pass == 1 ? left : whole, pass == 2 ? blue_color : green_color);
        draw(4);
        look(THIRD);
    }
    EACH("estêncil", x < SIDE / 2 ? blue : green);
}
/* What was drawn is the texture of another draw, which only sees a part of it */
static void read_surface(int width, int height) {
    begin(PICTURE, FOURTH, TRIANGLES);
    const uint32_t words[5] = {FIFTH >> 8, 10 << 20, (uint32_t)(width - 1) | (uint32_t)(height - 1) << 14, 4 | 5 << 3 | 6 << 6 | 7 << 9 | 14 << 20 | 9u << 28, (SIDE - 1) << 13};
    memcpy(r + TEST_PIXEL_DATA, words, sizeof words);
    r[TEST_PIXEL_DATA + 10] = 0;
    r[0xa095] = (uint32_t)width | (uint32_t)height << 16;
    r[0xa292] = 2;
    picture_corners(4, 4);
    memcpy(memory + TEST_CONSTANTS, (const float[]){2.0f * (float)width / SIDE, -2.0f * (float)height / SIDE, -1, 1}, 16);
    draw(3);
    look(FOURTH);
}
static void paint_surface(const float *color) {
    begin(PLAIN, FIFTH, STRIP);
    corners(4, whole, color);
    draw(4);
    video_present(FIFTH, SIDE, SIDE, 0);
}
static uint64_t copies(void) { VideoStats stats; video_stats(&stats); return stats.cuts; }
static void test_surface(void) {
    static uint8_t source[sizeof pixels];
    picture_on(FIFTH);
    memcpy(source, pixels, sizeof pixels);
    read_surface(48, 40);
    EACH("ler o que foi desenhado", x < 48 && y < 40 ? source + 4 * (y * SIDE + x) : nothing);
    /* From now on it has that size, and reading it again copies nothing */
    const uint64_t before = copies();
    paint_surface(green_color);
    read_surface(48, 40);
    EACH("ler de novo o que foi desenhado", x < 48 && y < 40 ? green : nothing);
    if (copies() != before) fail("ler de novo o que foi desenhado: ainda copia");
    /* Until someone wants all of it */
    read_surface(SIDE, SIDE);
    paint_surface(red_color);
    read_surface(SIDE, SIDE);
    EACH("ler tudo o que foi desenhado", red);
    paint_surface(green_color);
    read_surface(48, 40);
    EACH("ler uma parte depois de tudo", x < 48 && y < 40 ? green : red);
}
/* A surface is clear when its table says so, and the program only fills the table */
static void test_clear(void) {
    for (int pass = 0; pass < 2; ++pass) {
        begin(PLAIN, FIRST, STRIP);
        r[0xa31c] |= 1 << 13;
        r[0xa31f] = TABLE >> 8;
        r[0xa323] = 0xff0000ff;
        corners(4, left, green_color);
        if (pass) video_fill(TABLE, 4096);
        else corners(4, whole, (const float[]){0, 0, 1, 1});
        draw(4);
        look(FIRST);
    }
    EACH("limpar pela tabela", x < SIDE / 2 ? green : red);
}
/* Which side of a triangle is seen: the corners go against the clock, then with it. Both ways of the viewport,
 * and then both again with positions that are not cut. */
static void test_sides(void) {
    static const float against[3][2] = {{0, 0}, {0, 2 * SIDE}, {2 * SIDE, 0}}, with[3][2] = {{0, 0}, {2 * SIDE, 0}, {0, 2 * SIDE}};
    char seen[9] = "";
    for (int i = 0; i < 8; ++i) {
        begin(PLAIN, FOURTH + 0x100000 * (i + 1), TRIANGLES);
        corners(3, i & 1 ? with : against, green_color);
        r[0xa205] = 2; /* the back is not drawn, and the front is against the clock */
        if (i & 4) r[0xa204] |= 1 << 16;
        if (i & 2) {
            viewport(SIDE);
            memcpy(memory + TEST_CONSTANTS, (const float[]){2.0f / SIDE, 2.0f / SIDE, -1, -1}, 16);
        }
        draw(3);
        look(FOURTH + 0x100000 * (uint32_t)(i + 1));
        seen[i] = pixels[4 * (SIDE + 1) + 1] ? '1' : '0';
    }
    if (strcmp(seen, "10101010")) fail("lados dos triângulos: vi %s, esperado 10101010", seen);
}

/* Another resolution in the middle of the game: what is there, and is not drawn again, goes on */
static int halves = 2, all;
static void test_resized(void) {
    static const int others[] = {4, 3, 2};
    begin(PLAIN, FIRST, STRIP);
    corners(4, whole, red_color);
    draw(4);
    look(FIRST);
    bool good = true;
    for (int i = 0; good && i < 3; ++i) {
        video_scale(others[i], 1);
        begin(PLAIN, FIRST, STRIP);
        corners(4, left, i & 1 ? red_color : green_color);
        draw(4);
        look(FIRST);
        good = !memcmp(pixels + 4 * (SIDE + SIDE / 4), i & 1 ? red : green, 4) && !memcmp(pixels + 4 * (SIDE * SIDE - 2), red, 4) && !memcmp(pixels + 4 * (SIDE / 2 + 6), red, 4);
    }
    video_scale(halves, all);
    const uint8_t *a = pixels + 4 * (SIDE + SIDE / 4), *b = pixels + 4 * (SIDE * SIDE - 2);
    if (!good) fail("outra resolução: %02x%02x%02x%02x e %02x%02x%02x%02x; %s", a[0], a[1], a[2], a[3], b[0], b[1], b[2], b[3], said);
}
/* The image made larger by each filter, and the menu over it. A photo is a screen of 1280x720 */
static const char *const filters[VIDEO_FILTERS] = {"simples", "nitidez", "SGSR", "FSR"};
static void test_filter(void) {
    static uint32_t seen[3 * 1280 * 720], over[64 * 40];
    static const struct { int x, y; uint32_t color; const char *what; } points[] = {
        {0, 0, 0xff00ff00, "canto"}, {600, 100, 0xff00ff00, "esquerda"}, {680, 100, 0xff0000ff, "direita"}, {1279, 719, 0xff0000ff, "outro canto"},
        {640, 360, 0xffff0000, "menu"}, {611, 341, 0xffff0000, "canto do menu"}, {668, 378, 0xffff0000, "outro canto do menu"}, {600, 360, 0xff00ff00, "ao lado do menu"}, {680, 360, 0xff0000ff, "ao outro lado do menu"}};
    for (size_t i = 0; i < sizeof over / sizeof *over; ++i) over[i] = 0xffff0000; /* blue */
    begin(PLAIN, FIFTH, STRIP); /* so that it is there, whatever came before */
    corners(4, whole, red_color);
    draw(4);
    for (int filter = VIDEO_SHARP; filter < VIDEO_FILTERS; ++filter) {
        memset(seen, 0, sizeof seen);
        video_filter(filter);
        video_anisotropy(16);
        video_overlay(over, 60, 40, 64);
        video_photo(seen, NULL);
        look(FIFTH);
        begin(PLAIN, FIFTH, STRIP);
        corners(4, whole, red_color);
        draw(4);
        video_written(); /* the corners change in the middle of the frame */
        begin(PLAIN, FIFTH, STRIP);
        corners(4, left, green_color);
        draw(4);
        quiet = true; /* what it tells is for the game */
        look(FIFTH);
        quiet = false;
        video_overlay(NULL, 0, 0, 0);
        video_filter(VIDEO_BILINEAR);
        video_anisotropy(1);
        for (size_t i = 0; i < sizeof points / sizeof *points; ++i) {
            const uint32_t got = seen[points[i].y * 1280 + points[i].x];
            for (int c = 0; c < 32; c += 8)
                if (abs((int)(got >> c & 255) - (int)(points[i].color >> c & 255)) > 1) fail("filtro %s: %s é %08x, esperado %08x; %s", filters[filter], points[i].what, got, points[i].color, said);
        }
    }
}

/* The surface of the screen has the blue first and no alpha, and what is seen has to be opaque. Each draw reads what the one
 * before it made, and there is an image in between with the depth from -w to w. */
static void test_screen(void) {
    static uint32_t seen[3 * 1280 * 720];
    static const uint32_t steps[] = {0x7100000, 0x7200000, 0x7300000, 0x7400000};
    memset(seen, 0, sizeof seen);
    begin(PLAIN, FIFTH, STRIP); /* so that it is there, whatever came before */
    corners(4, whole, red_color);
    draw(4);
    video_photo(seen, NULL);
    look(FIFTH); /* the photo is of the frame after this one */
    for (int i = 0; i < 4; ++i) {
        const bool last = i == 3;
        if (!i) {
            begin(PLAIN, steps[0], STRIP);
            r[0xa204] = 0;
            real(0xa113, 0.5f);
            real(0xa114, 0.5f);
            corners(4, whole, (const float[]){1, 0.5f, 0, 0.5f});
            draw(4);
            continue;
        }
        begin(PICTURE, steps[i], STRIP);
        if (last) r[0xa31c] |= 1 << 11, r[0xa08e] = 7;
        const uint32_t words[5] = {steps[i - 1] >> 8, 10 << 20, (SIDE - 1) | (SIDE - 1) << 14, 4 | 5 << 3 | 6 << 6 | 7 << 9 | 14 << 20 | 9u << 28, (SIDE - 1) << 13};
        memcpy(r + TEST_PIXEL_DATA, words, sizeof words);
        r[TEST_PIXEL_DATA + 10] = 0;
        draw(4);
    }
    if (video_read(steps[3], pixels, sizeof pixels) != sizeof pixels) fail("tela: nada foi desenhado; %s", said);
    EACH("ordem das cores da tela", (const uint8_t[]){0, 128, 255, 0});
    quiet = true; /* what it tells is for the game */
    video_present(steps[3], SIDE, SIDE, 1);
    quiet = false;
    for (int i = 0; i < 1280 * 720; i += 1279)
        if ((seen[i] & 0xff) != 255 || abs((int)(seen[i] >> 8 & 0xff) - 128) > 1 || (seen[i] >> 16 & 0xff) || seen[i] >> 24 != 255)
            fail("tela: ponto %d = %08x, esperado ff0080ff", i, (unsigned)seen[i]);
}

/* The brightness as a game corrects it, from a texture of 8 bits, from one of 4 and from one of 5 with 1 of alpha, on a surface that goes back to the
 * memory, in the tiles of the PS4 */
void video_reads(uint64_t address, uint32_t size) { (void)address, (void)size; }
void video_shown(uint32_t width, uint32_t height) { (void)width, (void)height; }
int video_returns(uint64_t address) { return address >= (uintptr_t)memory && address < (uintptr_t)memory + TEST_MEMORY; }
static void test_light(void) {
    static uint8_t back[sizeof pixels];
    const uint64_t to = (uintptr_t)memory + TEST_FREE, small = (uintptr_t)memory + TEST_FREE + 0x5000;
    const uint32_t surface[8] = {(uint32_t)(to >> 8), (uint32_t)(to >> 40) | 10 << 20, (SIDE - 1) | (SIDE - 1) << 14, 4 | 5 << 3 | 6 << 6 | 7 << 9 | 13 << 20 | 9u << 28, (SIDE - 1) << 13};
    uint32_t four_bits[8] = {(uint32_t)(small >> 8), (uint32_t)(small >> 40) | 19 << 20, 15 | 15 << 14, 4 | 5 << 3 | 6 << 6 | 7 << 9 | 13 << 20 | 9u << 28, 15 << 13};
    static const char *const names[] = {"brilho", "textura de 4 bits", "textura de 5 bits"};
    for (int pass = 0; pass < 3; ++pass) {
        uint16_t colors[256];
        for (int i = 0; i < 256; ++i) {
            memset(memory + TEST_PICTURE + 4 * i, i, 4);
            colors[i] = pass == 2 ? (uint16_t)((i & 15) * 2 | (i >> 4) * 2 << 5 | (15 - (i & 15)) * 2 << 10 | 1 << 15) /* 1_5_5_5: X in the lowest bits */
                                  : (uint16_t)((i & 15) | (i >> 4) << 4 | (15 - (i & 15)) << 8 | 15 << 12);
        }
        if (pass == 2) four_bits[1] = (four_bits[1] & ~(63u << 20)) | 17 << 20;
        if (pass && !texture_store(four_bits, colors)) fail("%s: não coube", names[pass]);
        begin(LIGHT, 0, RECTANGLES);
        r[0xa318] = surface[0];
        r[0xa31d] = 13;
        if (pass) memcpy(r + TEST_PIXEL_DATA, four_bits, 20);
        r[TEST_PIXEL_DATA + 10] = 0;
        memcpy(memory + TEST_LIGHT, pass ? (const float[]){1, 1, 1} : (const float[]){2, 0.5f, 2}, 12);
        picture_corners(SIDE / 16, SIDE / 16);
        draw(3);
        if (video_read(to, pixels, sizeof pixels) != sizeof pixels) fail("brilho: nada foi desenhado; %s", said);
        for (int y = 0; y < SIDE; ++y)
            for (int x = 0; x < SIDE; ++x) {
                const int i = (y & 15) * 16 + (x & 15);
                const uint8_t c = (uint8_t)(sqrtf(2 * (float)i / 255) / 2 * 255 + 0.5f), a = (uint8_t)(sqrtf((float)i / 255) * 255 + 0.5f);
                const int k = pass == 2 ? 2 * 255 : 17, d = pass == 2 ? 31 : 1; /* from 5 bits: as the card, the nearest of 255 * v / 31 */
                same(names[pass], x, y, pass ? (const uint8_t[]){(uint8_t)(((x & 15) * k + d / 2) / d), (uint8_t)(((y & 15) * k + d / 2) / d), (uint8_t)(((15 - (x & 15)) * k + d / 2) / d), 255}
                                             : (const uint8_t[]){c, c, c, a});
            }
        quiet = true; /* it tells the first time */
        for (int i = 0; i < 3; ++i) video_present(FIRST, SIDE, SIDE, 0);
        quiet = false;
        if (texture_level(surface, 0, back, sizeof back) != sizeof back || memcmp(back, pixels, sizeof back)) fail("superfície devolvida: não é o que foi desenhado (%02x%02x%02x%02x)", back[0], back[1], back[2], back[3]);
    }
}

/* Corners that a shader computes are drawn from where it left them, and the program's memory does not have them */
static void test_computed(void) {
    uint32_t *const table = (uint32_t *)(memory + 0x6100), before[2] = {table[0], table[4]};
    const uint32_t there = (uint32_t)(uintptr_t)memory + TEST_FREE;
    const uint8_t dark[4] = {128, 0, 0, 128};
    memset(memory + TEST_FREE, 0, 24 * 4);
    corners(4, whole, red_color);
    table[0] = there, table[4] = there + 8;
    const char *problem_here = NULL;
    for (int frame = 0; frame < 4 && !problem_here; ++frame) { /* computed in the two first; and at last the program writes there */
        quiet = true; /* it tells what it computes */
        if (frame < 2) video_dispatch(test_shader_dispatch(HALF, TEST_CORNERS, TEST_FREE, 24));
        quiet = false;
        if (frame == 3) for (int i = 0; i < 24; ++i) ((float *)(memory + TEST_FREE))[i] = ((float *)(memory + TEST_CORNERS))[i] / (i % 6 < 2 ? 1 : 2);
        begin(PLAIN, FIRST, STRIP);
        r[0xa202] = 1 << 4;
        draw(4);
        if (video_read(FIRST, pixels, sizeof pixels) != sizeof pixels) { problem_here = "nada foi desenhado"; break; }
        for (int y = 1; y < (frame == 3 ? SIDE : SIDE / 2) - 1; ++y)
            for (int x = 1; x < (frame == 3 ? SIDE : SIDE / 2) - 1; ++x)
                for (int i = 0; i < 4; ++i) if (abs(pixels[4 * (y * SIDE + x) + i] - dark[i]) > 1) problem_here = frame == 3 ? "o que o programa gravou depois não vale" : "os pontos calculados não chegaram ao desenho";
        video_present(FIRST, SIDE, SIDE, 0);
    }
    table[0] = before[0], table[4] = before[1];
    if (problem_here) fail("pontos calculados: %s; %s", problem_here, said);
}

/* Corners that stay the same are copied once, and when they change the draw does too, in the same frame */
static void keep(bool ahead) { /* ahead: as the game does it, with another thread that looks before */
    /* Another size in the second time: what is at the same place with the same size is known as one that changes, and is not kept */
    enum { MOST = 60, FRAMES = 40 };
    const int CORNERS = ahead ? MOST : 48;
    static const float squares[2][4][2] = {{{0, 0}, {SIDE / 2, 0}, {0, SIDE}, {SIDE / 2, SIDE}}, {{SIDE / 2, 0}, {SIDE, 0}, {SIDE / 2, SIDE}, {SIDE, SIDE}}};
    uint32_t *const table = (uint32_t *)(memory + 0x6100); /* how many corners there are, in the two places that say it */
    const uint32_t few[2] = {table[2], table[6]};
    table[2] = table[6] = CORNERS;
    const char *problem_here = NULL;
    VideoStats before, after;
    video_stats(&before);
    for (int frame = 0; frame <= 2 * FRAMES && !problem_here; ++frame) { /* the left half; then the right one; and at last only the color of the first corners */
        const bool right = frame >= FRAMES, touched = frame == 2 * FRAMES;
        begin(PLAIN, FIRST, TRIANGLES);
        r[0xa08e] = 15;
        float at[MOST][2];
        for (int i = 0; i < CORNERS; ++i) memcpy(at[i], squares[right][(const int[]){0, 1, 2, 2, 1, 3}[i % 6]], 8);
        corners(CORNERS, at, touched ? green_color : red_color);
        if (ahead) {
            video_sent(1);
            svcSleepThread(200000);
        }
        draw(CORNERS);
        const bool looks = !frame || frame == FRAMES - 1 || frame == FRAMES || frame >= 2 * FRAMES - 1;
        if (!looks) { video_present(FIRST, SIDE, SIDE, 0); continue; }
        if (video_read(FIRST, pixels, sizeof pixels) != sizeof pixels) { problem_here = "nada foi desenhado"; break; }
        for (int y = 0; y < SIDE; ++y)
            for (int x = SIDE / 2 * right; x < SIDE / 2 * (1 + right); ++x)
                if (memcmp(pixels + 4 * (y * SIDE + x), touched ? green : red, 4)) problem_here = touched ? "a cor nova não chegou" : right ? "o lugar novo não chegou" : "o desenho mudou sozinho";
        video_present(FIRST, SIDE, SIDE, 0);
    }
    video_stats(&after);
    table[2] = few[0], table[6] = few[1];
    if (problem_here) fail("pontos guardados: %s; %s", problem_here, said);
    if (after.kept_used == before.kept_used || after.kept_changed - before.kept_changed != 2)
        fail("pontos guardados: %llu bytes, %llu mudaram", (unsigned long long)(after.kept_used - before.kept_used), (unsigned long long)(after.kept_changed - before.kept_changed));
    if (ahead && after.looked_ahead == before.looked_ahead) fail("a outra thread não conferiu nada");
}
static void test_kept(void) { keep(false); }
static void *look_ahead(void *unused) { video_look(); return unused; }
static void test_ahead(void) {
    pthread_t other;
    if (pthread_create(&other, NULL, look_ahead, NULL)) fail("a thread que confere não começou");
    jmp_buf outside;
    memcpy(&outside, &failed, sizeof failed);
    const bool good = !setjmp(failed);
    if (good) keep(true);
    memcpy(&failed, &outside, sizeof failed);
    video_look_stop();
    pthread_join(other, NULL);
    if (!good) longjmp(failed, 1);
}

/* A rectangle that puts one depth everywhere is a clear; one that leaves something out is not */
static void fill(uint32_t depth, uint32_t side, float value) {
    begin(PLAIN, 0, STRIP);
    r[0xa08e] = r[0xa08f] = r[0xa202] = 0;
    r[0xa00d] = r[0xa091] = r[0xa095] = side | side << 16;
    r[0xa010] = 3;
    r[0xa012] = r[0xa014] = depth >> 8;
    r[0xa016] = (side / 8 - 1) | (side / 8 - 1) << 11;
    r[0xa017] = side * side / 64 - 1;
    r[0xa200] = 1 << 1 | 1 << 2 | 7 << 4;
    const float half = (float)side / 2, values[6] = {half, half, -half, half, 0, value};
    memcpy(r + 0xa10f, values, sizeof values);
}
static void test_fill(void) {
    enum { SEEN = 0xd000000, HIDES = 0xe000000, STEPS = 5 };
    static const float blue_color[4] = {0, 0, 1, 1};
    /* All of it near: nothing is seen. All far: green. The left half near, as any other draw: red on the right. The right half
     * near, by the scissors: no blue. And far again: blue there */
    static const struct { const char *what; float depth; const float *color; const uint8_t *left, *right; } steps[STEPS] = {
        {"limpeza para perto", 0, red_color, nothing, nothing}, {"limpeza para longe", 1, green_color, green, green}, {"retângulo da metade", 0, red_color, green, red},
        {"limpeza da metade para perto", 0, blue_color, green, red}, {"limpeza da metade para longe", 1, blue_color, green, blue}};
    VideoStats before, after;
    video_stats(&before);
    for (int step = 0; step < STEPS; ++step) {
        fill(HIDES, SIDE, steps[step].depth);
        corners(4, step == 2 ? left : whole, red_color);
        if (step > 2) r[0xa090] = SIDE / 2 | 1u << 31;
        draw(4);
        if (step == 2 && !strncmp(said, "retângulo de profundidade desenhado", strlen("retângulo de profundidade desenhado"))) *said = 0; /* as it should */
        video_written(); /* the same corners change in the middle of the frame */
        in_front(PLAIN, SEEN, HIDES, STRIP, 0.5f);
        r[0xa090] = 0;
        r[0xa200] = 1 << 1 | 1 << 4; /* what is seen does not hide the next one */
        corners(4, whole, steps[step].color);
        draw(4);
        look(SEEN);
        EACH(steps[step].what, x < SIDE / 2 ? steps[step].left : steps[step].right);
    }
    video_stats(&after);
    if (after.fills - before.fills != 4 || after.slow_fills - before.slow_fills != 1)
        fail("limpezas: %llu de uma vez e %llu desenhadas, esperadas 4 e 1", (unsigned long long)(after.fills - before.fills), (unsigned long long)(after.slow_fills - before.slow_fills));
}

/* How long the video card takes with surfaces as large as the ones of a game: 24 layers with depth, each one nearer, on what
 * the screen has, and read at the end; and 24 with depth alone on 4096x4096, as a shadow */
static void large(uint32_t surface, uint32_t depth, uint32_t side_x, uint32_t side_y, int layer, bool smoke) {
    begin(PLAIN, surface, STRIP);
    if (!surface) r[0xa08e] = r[0xa08f] = r[0xa202] = 0;
    r[0xa00d] = r[0xa091] = r[0xa095] = side_x | side_y << 16;
    r[0xa319] = side_x / 8 - 1;
    r[0xa31a] = side_x * side_y / 64 - 1;
    r[0xa010] = 3;
    r[0xa012] = r[0xa014] = depth >> 8;
    r[0xa016] = (side_x / 8 - 1) | (side_y / 8 - 1) << 11;
    r[0xa017] = side_x * side_y / 64 - 1;
    r[0xa200] = 1 << 1 | 1 << 2 | 1 << 4;
    const float x = (float)side_x / 2, y = (float)side_y / 2, values[6] = {x, x, -y, y, 0, 0.9f - 0.03f * (float)(layer % 24)};
    memcpy(r + 0xa10f, values, sizeof values);
    if (!layer) r[0xa000] = 1, real(0xa00b, 1); /* a clear one to start with */
    if (smoke) { /* all in front, and each one over the others */
        r[0xa200] = 1 << 1 | 1 << 4;
        r[0xa1e0] = 4 | 5 << 8 | 1u << 30;
        real(0xa114, 0.5f);
    } else if (layer == 23) r[0xa095] = side_x / 2 | side_y << 16, r[0xa292] = 2; /* the nearest only on the left half */
    draw(4);
}
static double card_time(const VideoStats *from, const VideoStats *to) {
    uint64_t all = 0;
    for (int i = 0; i < VIDEO_WORKS; ++i) all += to->card[i] - from->card[i];
    const uint64_t frames = to->card_frames - from->card_frames;
    return frames ? (double)all / 1e6 / (double)frames : 0;
}
/* The depth is the texture of another draw, as the shadows of a game: 0.21 on the left and 0.24 on the right.
 * In all the colors and with alpha 1: deko3d gives that for a depth, whatever is asked, and games ask for the same colors. */
static void read_depth(const char *what, uint32_t depth, uint32_t width, uint32_t pitch, uint32_t height) {
    begin(PICTURE, FOURTH, TRIANGLES);
    const uint32_t words[5] = {depth >> 8, 4 << 20 | 7u << 26, (width - 1) | (height - 1) << 14, 4 | 4 << 3 | 4 << 6 | 1 << 9 | 14 << 20 | 9u << 28, (pitch - 1) << 13};
    memcpy(r + TEST_PIXEL_DATA, words, sizeof words);
    r[TEST_PIXEL_DATA + 10] = 0;
    picture_corners(4, 4);
    memcpy(memory + TEST_CONSTANTS, (const float[]){2, -2, -1, 1}, 16);
    draw(3);
    look(FOURTH);
    const uint8_t wanted[2][4] = {{54, 54, 54, 255}, {61, 61, 61, 255}};
    EACH(what, wanted[x >= SIDE / 2]);
}
static void measure(int tiles) {
    enum { WIDE = 1280, HIGH = 768, BYTES = WIDE * HIGH * 4, PICTURE_AT = 0x8000000, DEPTH_AT = 0x9000000, SHADOW_AT = 0xa000000 };
    video_tiles(tiles);
    for (int kind = 0; kind < 3; ++kind) {
        VideoStats start, end;
        for (int i = 0; i < 9; ++i) { /* the times of a frame are known two later */
            if (i == 4) video_stats(&start);
            corners(4, whole, kind == 2 ? (const float[]){0, 1, 0, 0.25f} : green_color);
            for (int layer = 0; layer < 24; ++layer) {
                if (kind == 2) large(PICTURE_AT, DEPTH_AT, WIDE, HIGH, layer, true);
                else if (kind) large(0, SHADOW_AT, 4096, 4096, layer, false);
                else large(PICTURE_AT, DEPTH_AT, WIDE, HIGH, layer, false);
            }
            video_present(PICTURE_AT, WIDE, 720, 0);
        }
        video_stats(&end);
        measured[kind][tiles] = card_time(&start, &end);
        if (kind == 2) continue;
        if (kind) read_depth("ler a profundidade da sombra", SHADOW_AT, 4096, 4096, 4096);
        else read_depth("ler a profundidade da cena", DEPTH_AT, WIDE, WIDE, 720); /* a part of it: copied */
    }
    for (int at_once = 0; at_once < 2 && !tiles; ++at_once) {
        VideoStats start, end;
        video_fills(at_once);
        for (int i = 0; i < 9; ++i) {
            if (i == 4) video_stats(&start);
            for (int turn = 0; turn < 24; ++turn) {
                fill(SHADOW_AT, 4096, (float)(turn & 1));
                corners(4, whole, green_color);
                draw(4);
            }
            video_present(PICTURE_AT, WIDE, 720, 0);
        }
        video_stats(&end);
        measured_fill[at_once] = card_time(&start, &end) / 24;
    }
    video_fills(1);
    uint32_t *seen = malloc(BYTES);
    const size_t size = seen ? video_read(PICTURE_AT, seen, BYTES) : 0;
    size_t wrong = 0;
    for (size_t i = 0; i < size / 4; ++i) wrong += seen[i] != 0xff00ff00;
    free(seen);
    if (size != BYTES || wrong) fail("superfície grande: %zu bytes, %zu pontos errados; %s", size, wrong, said);
}

/* As many computations in a frame as the game asks for: reading 4 bytes at a time (as with a buffer that does not start at
 * a multiple of 16) or 16, and past the near cache or through it */
static double measured_computing[4];
static void measure_computing(int way) {
    enum { MANY = 88, COUNT = 128 };
    VideoStats start, end;
    const uint32_t from = TEST_LARGE + (way & 1 ? 0 : 4), to = TEST_LARGE + 0x1000 + (way & 1 ? 0 : 4);
    for (uint32_t i = 0, next = 1; i < COUNT * 4; ++i) next = next * 1664525 + 1013904223, memcpy(memory + from + 4 * i, (const uint32_t[]){next >> 8}, 4);
    video_near(way >> 1);
    video_pieces(0);
    quiet = true;
    for (int i = 0; i < 24; ++i) {
        if (i == 4) video_stats(&start);
        for (uint32_t k = 0; k < MANY; ++k) video_dispatch(test_shader_dispatch(BONES, from, to + k * COUNT * 16, COUNT));
        video_present(0, SIDE, SIDE, 0);
    }
    quiet = false;
    video_stats(&end);
    video_pieces(-1);
    const uint64_t frames = end.card_frames - start.card_frames;
    measured_computing[way] = frames ? (double)(end.card[VIDEO_COMPUTE] - start.card[VIDEO_COMPUTE]) / 1e6 / (double)frames : 0;
}

/* Each filter with an image of 1280x720 where half of the pixels are by an edge, in the screen of the console and in the TV */
static double measured_filter[2][VIDEO_FILTERS];
static char filter_times[300];
static void measure_filters(void) {
    enum { PLACE = 0xf000000, WIDE = 1280, HIGH = 720, BARS = 160 };
    const float values[6] = {WIDE / 2, WIDE / 2, -HIGH / 2, HIGH / 2, 1, 0};
    video_scale(2, 0);
    for (int i = 0; i <= BARS; ++i) {
        const float x = (float)SIDE * (float)(i - 1) / BARS, to = i ? x + (float)SIDE / BARS / 2 : SIDE, from = i ? x : 0;
        begin(PLAIN, PLACE, STRIP);
        r[0xa00d] = r[0xa091] = r[0xa095] = WIDE | HIGH << 16;
        r[0xa319] = WIDE / 8 - 1;
        r[0xa31a] = WIDE * HIGH / 64 - 1;
        memcpy(r + 0xa10f, values, sizeof values);
        corners(4, (const float[4][2]){{from, 0}, {to, 0}, {from, SIDE}, {to, SIDE}}, i ? green_color : red_color);
        video_written();
        draw(4);
    }
    video_present(PLACE, WIDE, HIGH, 0);
    for (int tv = 0; tv < 2; ++tv)
        for (int filter = 0; filter < VIDEO_FILTERS; ++filter) {
            video_filter(filter);
            measured_filter[tv][filter] = video_filter_time(PLACE, tv ? 1920 : 1280, tv ? 1080 : 720);
        }
    video_filter(VIDEO_BILINEAR);
    const double *const here = measured_filter[0], *const there = measured_filter[1];
    snprintf(filter_times, sizeof filter_times, "filtros da imagem de 720, na tela do console: %.2f simples, %.2f nitidez, %.2f SGSR, %.2f FSR; na TV: %.2f simples, %.2f nitidez, %.2f SGSR, %.2f FSR ms",
             here[VIDEO_BILINEAR], here[VIDEO_SHARP], here[VIDEO_SGSR], here[VIDEO_FSR], there[VIDEO_BILINEAR], there[VIDEO_SHARP], there[VIDEO_SGSR], there[VIDEO_FSR]);
    for (int tv = 0; tv < 2; ++tv)
        for (int filter = 0; filter < VIDEO_FILTERS; ++filter) if (measured_filter[tv][filter] <= 0) fail("filtro %s: sem medida; %s", filters[filter], said);
}

/* What was seen to be there earlier in the same frame does not count after something is written, or drawn, in the place */
static void test_same_frame(void) {
    enum { PLACE = TEST_LARGE + 0x8000, TEXELS = 16 };
    uint32_t *const table = (uint32_t *)(memory + 0x6100), before[2] = {table[0], table[4]};
    const uint32_t there = (uint32_t)(uintptr_t)memory + TEST_FREE;
    memset(memory + TEST_FREE, 0, 24 * 4);
    corners(4, whole, green_color);
    quiet = true; /* it tells what it computes, and what goes back to the program */
    video_dispatch(test_shader_dispatch(HALF, TEST_CORNERS, TEST_FREE, 24));
    quiet = false;
    table[0] = there, table[4] = there + 8;
    begin(PLAIN, SECOND, STRIP);
    r[0xa202] = 1 << 4;
    draw(4); /* the computed ones: the left half */
    memcpy(memory + TEST_FREE, memory + TEST_CORNERS, 24 * 4);
    video_written();
    begin(PLAIN, FIRST, STRIP);
    draw(4); /* the ones of the program */
    table[0] = before[0], table[4] = before[1];
    look(FIRST);
    EACH("gravado no mesmo quadro", green);

    const uint64_t place = (uintptr_t)memory + PLACE;
    const uint32_t words[5] = {(uint32_t)(place >> 8), (uint32_t)(place >> 40) | 10 << 20, (TEXELS - 1) | (TEXELS - 1) << 14, 4 | 5 << 3 | 6 << 6 | 7 << 9 | 8 << 20 | 9u << 28, (SIDE - 1) << 13};
    for (int i = 0; i < SIDE * SIDE; ++i) memcpy(memory + PLACE + 4 * i, blue, 4);
    quiet = true;
    for (int turn = 0; turn < 2; ++turn) { /* the texture; and then the surface that is drawn there */
        if (turn) {
            corners(4, whole, red_color);
            video_written();
            begin(PLAIN, 0, STRIP);
            r[0xa318] = (uint32_t)(place >> 8);
            draw(4);
        }
        begin(PICTURE, turn ? SECOND : THIRD, RECTANGLES);
        memcpy(r + TEST_PIXEL_DATA, words, sizeof words);
        r[TEST_PIXEL_DATA + 10] = 0;
        picture_corners(SIDE / TEXELS, SIDE / TEXELS);
        video_written();
        draw(3);
    }
    look(SECOND);
    quiet = false;
    EACH("textura que virou superfície", red);
}

/* A bar that moves 16 pixels in each frame, in a scene of nine layers with depth, which goes to another surface, and a sign over it that stays. In
 * the frame made between two the bar is in the middle of the way and the sign is the same. Then everything is another place, once. Without the file that each person makes there is nothing to test */
static const char *between_told = "não testados, falta o limitlessnx-network.pack";
static void test_between(void) {
    enum { WIDE = 1280, HIGH = 768, PLACE = 0x8000000, DEEP = 0x9000000, LAST = 0xb000000, FRAMES = 6, ALL = FRAMES + 4, STEP = 16, LEFT = 300, RIGHT = 500 };
    static void *pack;
    static size_t size;
    static uint32_t seen[3 * 1280 * 720];
    if (!pack) {
        FILE *file = fopen("sdmc:/switch/victory-nx/limitlessnx-network.pack", "rb");
        if (!file) return;
        fseek(file, 0, SEEK_END);
        size = (size_t)ftell(file);
        rewind(file);
        pack = memalign(256, (size + 255) & ~(size_t)255);
        const bool whole_file = pack && fread(pack, 1, size, file) == size;
        fclose(file);
        if (!whole_file) { free(pack); pack = NULL; fail("quadros entre dois: não consegui ler o arquivo"); }
    }
    VideoStats start, end;
    video_stats(&start);
    video_between(VIDEO_BETWEEN_ALWAYS, pack, size);
    const float values[6] = {WIDE / 2, WIDE / 2, -HIGH / 2, HIGH / 2, 1, 0};
    for (int i = 0; i < ALL; ++i) {
        const float back = i < FRAMES ? 0.1f : 0.6f;
        const float left_side = (float)(LEFT + STEP * i) * SIDE / WIDE, right_side = (float)(RIGHT + STEP * i) * SIDE / WIDE;
        for (int layer = 0; layer < 10; ++layer) {
            if (layer < 9) corners(4, whole, (const float[]){back, back, back, 1});
            else corners(4, (const float[4][2]){{left_side, 0}, {right_side, 0}, {left_side, SIDE}, {right_side, SIDE}}, (const float[]){0.9f, 0.9f, 0.9f, 1});
            video_written();
            large(PLACE, DEEP, WIDE, HIGH, layer, false);
        }
        for (int over = 0; over < 2; ++over) { /* the image of the scene, and the sign */
        begin(over ? PLAIN : PICTURE, LAST, STRIP);
        r[0xa00d] = r[0xa091] = r[0xa095] = WIDE | HIGH << 16;
        r[0xa319] = WIDE / 8 - 1;
        r[0xa31a] = WIDE * HIGH / 64 - 1;
        memcpy(r + 0xa10f, values, sizeof values);
        if (!over) {
            const uint32_t words[5] = {PLACE >> 8, 10 << 20, (WIDE - 1) | (HIGH - 1) << 14, 4 | 5 << 3 | 6 << 6 | 7 << 9 | 14 << 20 | 9u << 28, (WIDE - 1) << 13};
            memcpy(r + TEST_PIXEL_DATA, words, sizeof words);
            r[TEST_PIXEL_DATA + 10] = 0;
            picture_corners(4, 4);
            memcpy(memory + TEST_CONSTANTS, (const float[]){2, -2, -1, 1}, 16);
            video_written();
            draw(3);
            continue;
        }
        r[0xa1e0] = 4 | 5 << 8 | 1u << 30;
        corners(4, (const float[4][2]){{17, 25}, {21, 25}, {17, 30}, {21, 30}}, (const float[]){0, 0, 1, 1}); /* from 340 to 420, and from 300 to 360 */
        video_written();
        draw(4);
        }
        quiet = i == FRAMES - 1; /* what the photo tells is for the game */
        if (i == FRAMES - 2) video_photo(seen, NULL);
        video_present(LAST, WIDE, 720, 0);
    }
    quiet = false;
    video_stats(&end);
    video_between(VIDEO_BETWEEN_NONE, NULL, 0);
    const uint32_t *const made = seen + 1280 * 720;
    int edges[2], worst = 0; /* of the frame and of the made one: where the bar ends */
    for (int k = 0; k < 2; ++k)
        for (edges[k] = 540; edges[k] < 640 && (seen[k * 1280 * 720 + 100 * 1280 + edges[k]] >> 8 & 255) > 127; ++edges[k]) {}
    for (int y = 306; y < 354; ++y)
        for (int x = 346; x < 414; ++x)
            for (int c = 0; c < 24; c += 8) {
                const int far = abs((int)(made[y * 1280 + x] >> c & 255) - (c == 16 ? 255 : 0));
                if (far > worst) worst = far;
            }
    const int now = RIGHT + STEP * (FRAMES - 1);
    const unsigned copies = (unsigned)(end.between_copies - start.between_copies), frames = (unsigned)(end.between_made - start.between_made), cuts = (unsigned)(end.between_cuts - start.between_cuts);
    if (copies != ALL || frames != ALL - 1 || cuts != 1 || abs(edges[0] - now) > 1 || edges[1] < now - STEP + 3 || edges[1] > now - 3 || worst > 24)
        fail("quadros entre dois: %u cópias, %u gerados e %u cortes; a barra acaba em %d, e no gerado em %d (de %d a %d); o letreiro difere em até %d; %s", copies, frames, cuts, edges[0], edges[1], now - STEP, now, worst, said);
    between_told = "certos";
}

static void (*const tests[])(void) = {test_picture, test_blocks, test_mixing, test_depth, test_only_depth, test_stencil, test_surface, test_clear, test_sides, test_screen, test_light, test_computed, test_kept, test_ahead, test_fill, test_gamma, test_changed, test_same_frame, test_resized, test_filter, test_between};
enum { TESTS = sizeof tests / sizeof *tests };
/* With 1.5 times the size, a point that is alone gets mixed with the ones next to it when it is read. These have none */
static bool even(void (*test)(void)) {
    static void (*const those[])(void) = {test_mixing, test_depth, test_stencil, test_clear, test_sides, test_screen, test_light, test_computed, test_fill, test_same_frame, test_resized, test_filter, test_between};
    for (size_t i = 0; i < sizeof those / sizeof *those; ++i) if (those[i] == test) return true;
    return false;
}
static void *run(void *unused) {
    (void)unused;
    static const char folder[] = "sdmc:/switch/victory-nx/teste-shaders";
    mkdir(folder, 0777);
    DIR *files = opendir(folder);
    for (struct dirent *file; files && (file = readdir(files));) {
        char path[400];
        snprintf(path, sizeof path, "%s/%s", folder, file->d_name);
        if (strstr(file->d_name, ".dksh") || strstr(file->d_name, ".pack")) remove(path);
    }
    if (files) closedir(files);
    for (volatile int pass = 0; pass < PASSES; ++pass) { /* the ones after the first find the shaders in the card, and are drawn in tiles of each size; in the last one each draw goes alone */
        const u64 start = armGetSystemTick();
        video_tiles(pass < VIDEO_WAYS ? pass : 0);
        video_pieces(pass == VIDEO_WAYS ? 1 : -1);
        video_near(pass & 1);
        larger = pass >= PLAIN_PASSES;
        halves = pass < PLAIN_PASSES ? 2 : pass == PLAIN_PASSES ? 4 : 3, all = larger;
        video_scale(halves, all);
        if (!video_start(folder, say)) { snprintf(problem, sizeof problem, "a placa de vídeo não começou"); break; }
        for (volatile int i = 0; i < TESTS; ++i) { /* one that fails does not hide the others */
            if (pass == PASSES - 1 && !even(tests[i])) continue;
            if (!setjmp(failed)) { tests[i](); continue; }
            const size_t size = strlen(problems);
            if (!pass || larger || !size) snprintf(problems + size, sizeof problems - size, "%s%s%s", size ? " | " : "", pass == PASSES - 1 ? "com 1,5 vez o tamanho: " : pass == PLAIN_PASSES ? "com 2 vezes o tamanho: " : pass == VIDEO_WAYS ? "em pedaços: " : pass ? "em blocos: " : "", problem);
            *said = 0;
        }
        if (setjmp(failed)) { video_stop(); break; }
        milliseconds[pass] = (double)armTicksToNs(armGetSystemTick() - start) / 1e6;
        VideoStats stats;
        video_stats(&stats);
        compiled[pass] = stats.compiled;
        translated[pass] = stats.shaders - stats.recalled;
        unlike += stats.unlike;
        for (int i = 0; pass < 2 && i < VIDEO_MAKINGS; ++i) making[pass][i] = (double)armTicksToNs(stats.making[i]) / 1e6;
        if (pass == 1) {
            for (int way = 0; way < VIDEO_WAYS; ++way) measure(way);
            for (int way = 0; way < 4; ++way) measure_computing(way);
            video_near(1);
            measure_filters();
        }
        if (pass == VIDEO_WAYS && !stats.pieces) fail("nenhum pedaço foi mandado antes do fim");
        video_stats(&stats);
        if (stats.bad_shaders || stats.bad_textures || stats.bad_inputs || stats.skipped || stats.refused || *said)
            fail("shaders %u, texturas %u, entradas %u e desenhos %llu que falharam; %s", stats.bad_shaders, stats.bad_textures, stats.bad_inputs,
                 (unsigned long long)stats.skipped, said);
        video_stop();
    }
    video_scale(2, 0);
    if (!*problems && *problem) snprintf(problems, sizeof problems, "%s", problem);
    return NULL;
}
int test_draw(void) {
    const uint32_t *in;
    uint32_t *out;
    memory = memalign(256, TEST_MEMORY);
    CHECK(memory);
    test_shaders_start(memory, &in, &out);
    pthread_attr_t attributes;
    pthread_t thread;
    pthread_attr_init(&attributes);
    pthread_attr_setstacksize(&attributes, 2 << 20);
    CHECK_EQ(pthread_create(&thread, &attributes, run, NULL), 0);
    pthread_join(thread, NULL);
    pthread_attr_destroy(&attributes);
    free(memory);
    if (*problems) { /* what was measured is worth seeing all the same */
        const size_t size = strlen(problems);
        snprintf(problems + size, sizeof problems - size, " | %s", filter_times);
        check_failed("desenho", 0, problems, 0, 1);
    }
    for (int pass = 1; pass < PASSES; ++pass) {
        CHECK_EQ(compiled[pass], 0);
        CHECK_EQ(translated[pass], 0);
    }
    CHECK_EQ(unlike, 0);
    test_note("20 tipos de desenho certos, quadros gerados entre dois %s, também em blocos, em pedaços e com 1,5 e 2 vezes o tamanho; %u shaders feitos em %.0f ms (tradução %.0f, cartão %.0f, compilação %.0f), e do cartão em %.0f ms (tradução %.0f, cartão %.1f); sem blocos e em blocos de 64, 128 e 256: cena %.2f %.2f %.2f %.2f ms, sombra %.2f %.2f %.2f %.2f ms, fumaça %.2f %.2f %.2f %.2f ms; limpar 4096x4096 com um retângulo %.3f ms, de uma vez %.3f; 88 contas de personagens lendo de 4 em 4 bytes %.2f ms e de 16 em 16 %.2f, pelo cache de perto %.2f e %.2f; %s", between_told, compiled[0],
              milliseconds[0], making[0][0], making[0][1], making[0][2], milliseconds[1], making[1][0], making[1][1], measured[0][0], measured[0][1], measured[0][2], measured[0][3], measured[1][0], measured[1][1], measured[1][2], measured[1][3], measured[2][0],
              measured[2][1], measured[2][2], measured[2][3], measured_fill[0], measured_fill[1], measured_computing[0], measured_computing[1], measured_computing[2], measured_computing[3],
              filter_times);
    return 0;
}

/* ---- The video card stops, because of an address that does not exist, and is started again ---- */
static char told[4][400];
static unsigned times_told, faults;
static void say_all(const char *text) { if (times_told < 4) snprintf(told[times_told], sizeof *told, "%s", text); ++times_told; }
static void paint(uint32_t surface, const float *color) {
    begin(PLAIN, surface, STRIP);
    corners(4, whole, color);
    draw(4);
}
static void *stop_it(void *unused) {
    (void)unused;
    *said = *problem = 0;
    video_tiles(0);
    video_pieces(-1);
    if (!video_start("sdmc:/switch/victory-nx/teste-shaders", say_all)) { snprintf(problem, sizeof problem, "a placa de vídeo não começou"); return NULL; }
    if (!setjmp(failed)) {
        paint(FIRST, red_color);
        look(FIRST);
        EACH("antes de parar", red);
        for (volatile unsigned turn = 1; turn <= 2; ++turn) { /* the second time, soon after the first */
            video_break();
            for (int i = 0; i < 6; ++i) {
                paint(SECOND, turn & 1 ? green_color : red_color);
                video_present(SECOND, SIDE, SIDE, 0);
            }
            look(SECOND);
            EACH("depois de voltar", turn & 1 ? green : red);
            VideoStats stats;
            video_stats(&stats);
            faults = stats.faults;
            if (faults != turn) fail("a placa parou %u vezes, esperadas %u", faults, turn);
        }
        for (int i = 0; i < 6; ++i) video_present(SECOND, SIDE, SIDE, 0);
        picture_on(THIRD);
    }
    video_stop();
    return NULL;
}
int test_break(void) {
    /* The system closes who made the video card stop, 7 to 9 seconds later. It can be asked to wait
     * (appletSetDelayTimeToAbortOnGpuError), but in 22.5.0 it refuses more than 3 seconds. So this is only for who wants it */
    if (access("sdmc:/switch/victory-nx/parar.txt", F_OK)) {
        test_note("pulado, porque depois dele o console fecha o programa; roda se houver um arquivo parar.txt na pasta do programa");
        return 0;
    }
    const uint32_t *in;
    uint32_t *out;
    memory = memalign(256, TEST_MEMORY);
    CHECK(memory);
    test_shaders_start(memory, &in, &out);
    pthread_attr_t attributes;
    pthread_t thread;
    pthread_attr_init(&attributes);
    pthread_attr_setstacksize(&attributes, 2 << 20);
    CHECK_EQ(pthread_create(&thread, &attributes, stop_it, NULL), 0);
    pthread_join(thread, NULL);
    pthread_attr_destroy(&attributes);
    free(memory);
    if (*problem) {
        snprintf(problems, sizeof problems, "%s | %s", problem, told[0]);
        check_failed("placa de vídeo", 0, problems, 0, 1);
    }
    CHECK(strstr(told[0], "0x1000"));
    test_note("parou e voltou %u vezes; agora o console vai fechar o programa; %s; %s", faults, told[0], told[1]);
    return 0;
}
