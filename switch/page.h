/* SPDX-License-Identifier: GPL-2.0-or-later
 * A page of text drawn by the CPU into an RGBA image. Portable, so tests/test_page.c runs on the PC. */
#ifndef VICTORY_PAGE_H
#define VICTORY_PAGE_H
#include <stdint.h>

enum { PAGE_WIDTH = 1280, PAGE_HEIGHT = 720, GLYPH = 16, LINE = 24 }; /* LINE: height of a row, with the space */
enum { PAGE_COLUMNS = PAGE_WIDTH / GLYPH, PAGE_ROWS = PAGE_HEIGHT / LINE };
/* 0xAABBGGRR, the byte order of RGBA8 */
#define RGB(r, g, b) (0xff000000u | (uint32_t)(b) << 16 | (uint32_t)(g) << 8 | (uint32_t)(r))

typedef struct {
    uint32_t *pixels;     /* PAGE_WIDTH * PAGE_HEIGHT */
    const uint16_t *font; /* 256 glyphs of 16 rows, code page 437, leftmost pixel in the top bit */
} Page;

void page_clear(Page *page);
/* Draws UTF-8 text at a column and row; what does not fit in the line is cut. Returns the next column. */
int page_text(Page *page, int column, int row, uint32_t color, const char *text);
#endif
