/* SPDX-License-Identifier: GPL-2.0-or-later
 * Textures in the organizations of the PS4, where each pixel has the number of its place in the memory: the rows that come
 * out have to say the right places. */
#include "../../video/video.h"
#include "../check.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { MEMORY = 8 << 20, RGBA8 = 10, R8 = 1, RG16 = 5, RGBA4 = 19, BC1 = 35, BC3 = 37, LINEAR = 8, SCREEN_2D = 10, THIN_1D = 13, THIN_2D = 14 };
static uint8_t *memory, *rows;

int shader_can_read(uint64_t address, uint64_t size) {
    return address >= (uintptr_t)memory && address + size <= (uintptr_t)memory + MEMORY;
}
static void describe(uint32_t *t, int format, int organization, uint32_t width, uint32_t height, uint32_t pitch, uint32_t levels) {
    const uint64_t address = (uintptr_t)memory >> 8;
    const uint32_t words[8] = {(uint32_t)address, (uint32_t)(address >> 32) | (uint32_t)format << 20, (width - 1) | (height - 1) << 14,
                               4 | 5 << 3 | 6 << 6 | 7 << 9 | (levels - 1) << 16 | (uint32_t)organization << 20 | (levels > 1) << 25 | 9u << 28,
                               (pitch - 1) << 13, 0, 0, 0};
    memcpy(t, words, sizeof words);
}
static uint32_t bit(uint32_t v, int n) { return v >> n & 1; }
/* Inside a tile of 8x8 */
static uint32_t thin(uint32_t x, uint32_t y) {
    return bit(x, 0) | bit(y, 0) << 1 | bit(x, 1) << 2 | bit(y, 1) << 3 | bit(x, 2) << 4 | bit(y, 2) << 5;
}
static uint32_t screen(uint32_t x, uint32_t y) {
    return bit(x, 0) | bit(x, 1) << 1 | bit(y, 0) << 2 | bit(x, 2) << 3 | bit(y, 1) << 4 | bit(y, 2) << 5;
}
/* Each element says its number, in as many bytes as it has */
static void number(uint32_t size) {
    for (uint32_t i = 0; i < MEMORY / size; ++i) {
        memset(memory + (size_t)i * size, 0, size);
        memcpy(memory + (size_t)i * size, &i, size < 4 ? size : 4);
    }
}
static uint32_t got(uint32_t index, uint32_t size) {
    uint32_t value = 0;
    memcpy(&value, rows + (size_t)index * size, size < 4 ? size : 4);
    return value;
}

/* The small tiles one after the other: every level, in all sizes of an element */
static int test_small_tiles(int format, uint32_t size, uint32_t side, uint32_t width, uint32_t height, uint32_t levels) {
    uint32_t t[8], at = 0;
    const uint32_t mask = size < 4 ? (1u << 8 * size) - 1 : ~0u;
    number(size);
    describe(t, format, THIN_1D, width, height, width, levels);
    for (uint32_t level = 0; level < levels; ++level) {
        uint32_t w = width >> level, h = height >> level;
        w = ((w ? w : 1) + side - 1) / side;
        h = ((h ? h : 1) + side - 1) / side;
        CHECK_EQ(texture_level(t, level, rows, MEMORY), w * h * size);
        uint32_t pitch = (w + 7) & ~7u;
        const uint32_t tall = (h + 7) & ~7u;
        while (pitch * tall * size % 256) pitch += 8;
        for (uint32_t y = 0; y < h; ++y)
            for (uint32_t x = 0; x < w; ++x)
                CHECK_EQ(got(y * w + x, size), (at + (y / 8 * (pitch / 8) + x / 8) * 64 + thin(x & 7, y & 7)) & mask);
        at += pitch * tall;
    }
    return 0;
}
/* The large ones, shared between the parts of the memory: each tile of 8x8 is in order, and nothing comes twice */
static int test_large_tiles(int organization, uint32_t width, uint32_t height) {
    static uint8_t seen[MEMORY / 4];
    uint32_t t[8];
    number(4);
    memset(seen, 0, sizeof seen);
    describe(t, RGBA8, organization, width, height, width, 1);
    CHECK_EQ(texture_level(t, 0, rows, MEMORY), width * height * 4);
    for (uint32_t y = 0; y < height; ++y)
        for (uint32_t x = 0; x < width; ++x) {
            const uint32_t place = got(y * width + x, 4);
            CHECK_EQ(place % 64, organization == SCREEN_2D ? screen(x & 7, y & 7) : thin(x & 7, y & 7));
            CHECK_EQ(place / 64, got((y & ~7u) * width + (x & ~7u), 4) / 64);
            CHECK(place < ((width + 127) & ~127u) * ((height + 127) & ~127u) && !seen[place]++);
        }
    return 0;
}
/* What is put back is where it was, and nothing else changes */
static int test_back(int format, uint32_t size, int organization, uint32_t width, uint32_t height, uint32_t pitch) {
    uint32_t t[8];
    number(size);
    describe(t, format, organization, width, height, pitch, 1);
    const size_t bytes = texture_level(t, 0, rows, MEMORY);
    CHECK_EQ(bytes, width * height * size);
    uint8_t *before = malloc(MEMORY);
    CHECK(before);
    memcpy(before, memory, MEMORY);
    for (uint32_t i = 0; i < width * height; ++i) { /* out of its place, and then back */
        uint32_t place = got(i, size);
        memset(memory + (size_t)place * size, 0xee, size);
    }
    CHECK(texture_store(t, rows));
    const bool same = !memcmp(before, memory, MEMORY);
    free(before);
    CHECK(same);
    memset(rows, 0x55, bytes);
    CHECK(texture_store(t, rows));
    memset(rows, 0, bytes);
    CHECK_EQ(texture_level(t, 0, rows, MEMORY), bytes);
    for (size_t i = 0; i < bytes; ++i) CHECK_EQ(rows[i], 0x55);
    describe(t, format, organization, 4096, 4096, 4096, 1); /* does not fit */
    CHECK(!texture_store(t, rows));
    return 0;
}
/* 4 bits for each color come out as 8 */
static int test_four_bits(void) {
    uint32_t t[8];
    uint16_t colors[32 * 32];
    for (int i = 0; i < 32 * 32; ++i) colors[i] = (uint16_t)(i * 40503u >> 3);
    describe(t, RGBA4, THIN_1D, 32, 32, 32, 1);
    CHECK(texture_store(t, colors));
    CHECK_EQ(texture_level(t, 0, rows, MEMORY), sizeof colors * 2);
    for (int i = 0; i < 32 * 32 * 4; ++i) CHECK_EQ(rows[i], (colors[i / 4] >> i % 4 * 4 & 15) * 17);
    return 0;
}
static int test_rows(void) {
    uint32_t t[8];
    number(4);
    describe(t, RGBA8, LINEAR, 60, 20, 64, 1);
    CHECK_EQ(texture_level(t, 0, rows, MEMORY), 60 * 20 * 4);
    for (uint32_t y = 0; y < 20; ++y) for (uint32_t x = 0; x < 60; ++x) CHECK_EQ(got(y * 60 + x, 4), y * 64 + x);
    CHECK_EQ(texture_level(t, 1, rows, MEMORY), 0);
    describe(t, RGBA8, LINEAR, 4096, 4096, 4096, 1); /* does not fit in the memory */
    CHECK_EQ(texture_level(t, 0, rows, MEMORY), 0);
    describe(t, 0, LINEAR, 64, 64, 64, 1);
    CHECK_EQ(texture_level(t, 0, rows, MEMORY), 0);
    return 0;
}

int main(void) {
    uint8_t *all = malloc(MEMORY + 65536);
    rows = malloc(MEMORY);
    if (!all || !rows) return 2;
    memory = (uint8_t *)(((uintptr_t)all + 65535) & ~(uintptr_t)65535);
    if (test_rows() || test_small_tiles(RGBA8, 4, 1, 200, 60, 1) || test_small_tiles(RGBA8, 4, 1, 128, 64, 8) ||
        test_small_tiles(R8, 1, 1, 64, 64, 7) || test_small_tiles(RG16, 4, 1, 24, 40, 1) || test_small_tiles(BC1, 8, 4, 256, 128, 9) ||
        test_small_tiles(BC3, 16, 4, 128, 128, 8) || test_large_tiles(THIN_2D, 256, 256) || test_large_tiles(THIN_2D, 512, 128) ||
        test_large_tiles(SCREEN_2D, 1280, 768) || test_back(RGBA8, 4, THIN_1D, 128, 64, 128) ||
        test_back(RGBA8, 4, THIN_2D, 128, 64, 128) || test_back(RGBA8, 4, SCREEN_2D, 256, 128, 256) || test_back(RGBA8, 4, LINEAR, 100, 64, 128) ||
        test_back(RG16, 4, THIN_1D, 24, 40, 24) || test_four_bits()) return 1;
    puts("texturas: ok");
    return 0;
}
