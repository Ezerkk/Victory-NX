/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "check.h"
#include "../switch/page.h"
#include <string.h>

int main(void) {
    static uint16_t font[256 * 16];
    /* every glyph shows its own code in row 5, and all of it row 0 */
    for (int c = 0; c < 256; ++c) font[c * 16 + 5] = (uint16_t)c;
    for (int c = 0; c < 256; ++c) font[c * 16] = 0xffff;
    size_t n = PAGE_WIDTH * PAGE_HEIGHT;
    uint32_t *memory = malloc((n + 2 * PAGE_WIDTH) * 4);
    for (size_t i = 0; i < n + 2 * PAGE_WIDTH; ++i) memory[i] = 0x12345678; /* guards before and after */
    Page p = {memory + PAGE_WIDTH, font};
    page_clear(&p); CHECK_EQ(p.pixels[0], 0); CHECK_EQ(p.pixels[n - 1], 0);
    CHECK_EQ(page_text(&p, 1, 2, 0xff0000ff, "A\xc3\xa7\xc3\xa3"), 4); /* "Aca" with cedilla and tilde */
    uint32_t *row = p.pixels + (2 * LINE + 5) * PAGE_WIDTH;
    for (int x = 0; x < 16; ++x) {
        CHECK_EQ(row[16 + x] != 0, 'A' >> (15 - x) & 1);
        CHECK_EQ(row[32 + x] != 0, 'c' >> (15 - x) & 1);
        CHECK_EQ(row[48 + x] != 0, 'a' >> (15 - x) & 1);
    }
    /* the tilde is where the row 0 of the letter would be and over it; the cedilla is under the letter, which stays whole */
#define AT(x, y) (p.pixels[(2 * LINE + (y)) * PAGE_WIDTH + (x)] != 0)
    CHECK_EQ(AT(16, 0), 1); CHECK_EQ(AT(32, 0), 1); CHECK_EQ(AT(48, 0), 0);
    static const char *const tilde[2] = {".##..#", "#..##."}, *const cedilla[2] = {"...#..", "..##.."};
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 12; ++x) {
            CHECK_EQ(AT(48 + 4 + x, y - 2), tilde[y / 2][x / 2] == '#');
            CHECK_EQ(AT(32 + 4 + x, y + 14), cedilla[y / 2][x / 2] == '#');
        }
    /* long lines, the last corner, bad UTF-8 and places outside the page */
    char line[300]; memset(line, 0x7f, sizeof line - 1); line[299] = 0;
    CHECK_EQ(page_text(&p, 0, PAGE_ROWS - 1, 1, line), PAGE_COLUMNS);
    CHECK_EQ(page_text(&p, 0, PAGE_ROWS, 1, "x"), 0); CHECK_EQ(page_text(&p, -1, 0, 1, "x"), -1);
    CHECK_EQ(page_text(&p, PAGE_COLUMNS, 0, 1, "x"), PAGE_COLUMNS); CHECK_EQ(page_text(&p, 0, 0, 1, "\xc3"), 1);
    CHECK_EQ(page_text(&p, PAGE_COLUMNS - 1, 0, 1, "\xc3\x89"), PAGE_COLUMNS); CHECK_EQ(page_text(&p, PAGE_COLUMNS - 1, PAGE_ROWS - 1, 1, "\xc3\x87"), PAGE_COLUMNS); /* marks at the edges */
    CHECK_EQ(page_text(&p, 0, 0, 1, "ab\ncd"), 2);
    for (int i = 0; i < PAGE_WIDTH; ++i) { CHECK_EQ(memory[i], 0x12345678); CHECK_EQ(p.pixels[n + (size_t)i], 0x12345678); }
    puts("page: ok"); return 0;
}
