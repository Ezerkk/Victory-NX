/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "page.h"
#include <stdbool.h>
#include <string.h>

void page_clear(Page *page) { memset(page->pixels, 0, sizeof(uint32_t) * PAGE_WIDTH * PAGE_HEIGHT); }

/* The letters with marks of the font are not in line with the others, and their marks look flat: only the letter comes from the font.
 * A mark has two rows of six points, each of 2x2 pixels, the leftmost in the top bit, over the 12 pixels where a letter is. */
enum { ACUTE = 1, GRAVE, CIRCUMFLEX, TILDE, CEDILLA, POINT = 2, POINTS = 6, LOWER = 4 /* where a small letter starts: over it is only the dot of the i */ };
static const uint8_t marks[][2] = {[ACUTE] = {000006, 000014}, [GRAVE] = {000060, 000014}, [CIRCUMFLEX] = {000014, 000063}, [TILDE] = {000031, 000046}, [CEDILLA] = {000004, 000014}};
static uint8_t glyph(uint32_t c, int *mark) {
    static const struct { uint16_t unicode; char letter; uint8_t mark; } map[] = {
        {0xe1, 'a', ACUTE}, {0xe0, 'a', GRAVE}, {0xe2, 'a', CIRCUMFLEX}, {0xe3, 'a', TILDE}, {0xe7, 'c', CEDILLA}, {0xe9, 'e', ACUTE}, {0xea, 'e', CIRCUMFLEX}, {0xed, 'i', ACUTE},
        {0xf3, 'o', ACUTE}, {0xf4, 'o', CIRCUMFLEX}, {0xf5, 'o', TILDE}, {0xfa, 'u', ACUTE}, {0xc7, 'C', CEDILLA}, {0xc9, 'E', ACUTE}, {0xc3, 'A', TILDE}, {0xd5, 'O', TILDE}};
    *mark = 0;
    if (c < 0x80) return (uint8_t)c;
    if (c == 0xb0) return 0xf8; /* degree */
    for (unsigned i = 0; i < sizeof map / sizeof *map; ++i)
        if (map[i].unicode == c) { *mark = map[i].mark; return (uint8_t)map[i].letter; }
    return '?';
}
static void draw_mark(Page *page, int x, int y, int mark, uint32_t color) {
    for (int j = 0; j < 2 * POINT; ++j) {
        if (y + j < 0) continue; /* over the first row of the page there is no place */
        for (int i = 0; i < POINTS * POINT; ++i)
            if (marks[mark][j / POINT] >> (POINTS - 1 - i / POINT) & 1) page->pixels[(y + j) * PAGE_WIDTH + x + i] = color;
    }
}

static uint32_t next_character(const unsigned char **text) {
    const unsigned char *t = *text;
    if (t[0] >= 0xc2 && t[0] < 0xe0 && (t[1] & 0xc0) == 0x80) {
        *text = t + 2;
        return (uint32_t)(t[0] & 0x1f) << 6 | (t[1] & 0x3f);
    }
    *text = t + 1;
    return t[0] < 0x80 ? t[0] : 0xfffd;
}

int page_text(Page *page, int column, int row, uint32_t color, const char *text) {
    const unsigned char *t = (const unsigned char *)text;
    if (row < 0 || row >= PAGE_ROWS || column < 0) return column;
    while (*t && *t != '\n' && column < PAGE_COLUMNS) {
        int mark;
        const uint8_t code = glyph(next_character(&t), &mark);
        const bool over = mark && mark != CEDILLA, small = code >= 'a';
        if (mark) draw_mark(page, column * GLYPH + GLYPH - POINTS * POINT, row * LINE + (over ? small ? -2 : -6 : GLYPH - 2), mark, color);
        for (int y = over && small ? LOWER : 0; y < GLYPH; ++y) { /* the mark is in the place of the dot of the i */
            uint16_t bits = page->font[code * GLYPH + y];
            uint32_t *line = page->pixels + (row * LINE + y) * PAGE_WIDTH + column * GLYPH;
            for (int x = 0; x < GLYPH; ++x)
                if (bits >> (15 - x) & 1) line[x] = color;
        }
        ++column;
    }
    return column;
}
