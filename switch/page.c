/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "page.h"
#include <string.h>

void page_clear(Page *page) { memset(page->pixels, 0, sizeof(uint32_t) * PAGE_WIDTH * PAGE_HEIGHT); }

/* Unicode to code page 437, for Portuguese. It has no a/o with tilde: those take theirs from n-tilde. */
static uint8_t glyph(uint32_t c, int *tilde) {
    static const struct { uint16_t unicode; uint8_t cp437, tilde; } map[] = {
        {0xe1, 0xa0, 0}, {0xe0, 0x85, 0}, {0xe2, 0x83, 0}, {0xe3, 'a', 1}, {0xe7, 0x87, 0}, {0xe9, 0x82, 0},
        {0xea, 0x88, 0}, {0xed, 0xa1, 0}, {0xf3, 0xa2, 0}, {0xf4, 0x93, 0}, {0xf5, 'o', 1}, {0xfa, 0xa3, 0},
        {0xc7, 0x80, 0}, {0xc9, 0x90, 0}, {0xb0, 0xf8, 0},
    };
    *tilde = 0;
    if (c < 0x80) return (uint8_t)c;
    for (unsigned i = 0; i < sizeof map / sizeof *map; ++i)
        if (map[i].unicode == c) { *tilde = map[i].tilde; return map[i].cp437; }
    return '?';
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
        int tilde;
        uint8_t code = glyph(next_character(&t), &tilde);
        for (int y = 0; y < GLYPH; ++y) {
            uint16_t bits = page->font[(tilde && y < 4 ? 0xa4 : code) * GLYPH + y];
            uint32_t *line = page->pixels + (row * LINE + y) * PAGE_WIDTH + column * GLYPH;
            for (int x = 0; x < GLYPH; ++x)
                if (bits >> (15 - x) & 1) line[x] = color;
        }
        ++column;
    }
    return column;
}
