/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "check.h"
#include "../switch/page.h"
#include <string.h>

int main(void) {
    static uint16_t font[256 * 16];
    /* every glyph shows its own code in row 5; n-tilde also marks row 0 */
    for (int c = 0; c < 256; ++c) font[c * 16 + 5] = (uint16_t)c;
    font[0xa4 * 16] = 0x8000;
    size_t n = PAGE_WIDTH * PAGE_HEIGHT;
    uint32_t *memory = malloc((n + 2 * PAGE_WIDTH) * 4);
    for (size_t i = 0; i < n + 2 * PAGE_WIDTH; ++i) memory[i] = 0x12345678; /* guards before and after */
    Page p = {memory + PAGE_WIDTH, font};
    page_clear(&p); CHECK_EQ(p.pixels[0], 0); CHECK_EQ(p.pixels[n - 1], 0);
    CHECK_EQ(page_text(&p, 1, 2, 0xff0000ff, "A\xc3\xa7\xc3\xa3"), 4); /* "Aca" with cedilla and tilde */
    uint32_t *row = p.pixels + (2 * LINE + 5) * PAGE_WIDTH;
    for (int x = 0; x < 16; ++x) {
        CHECK_EQ(row[16 + x] != 0, 'A' >> (15 - x) & 1);
        CHECK_EQ(row[32 + x] != 0, 0x87 >> (15 - x) & 1);
        CHECK_EQ(row[48 + x] != 0, 'a' >> (15 - x) & 1);
    }
    CHECK_EQ(p.pixels[2 * LINE * PAGE_WIDTH + 48], 0xff0000ff); CHECK_EQ(p.pixels[2 * LINE * PAGE_WIDTH + 16], 0);
    /* long lines, the last corner, bad UTF-8 and places outside the page */
    char line[300]; memset(line, 0x7f, sizeof line - 1); line[299] = 0;
    CHECK_EQ(page_text(&p, 0, PAGE_ROWS - 1, 1, line), PAGE_COLUMNS);
    CHECK_EQ(page_text(&p, 0, PAGE_ROWS, 1, "x"), 0); CHECK_EQ(page_text(&p, -1, 0, 1, "x"), -1);
    CHECK_EQ(page_text(&p, PAGE_COLUMNS, 0, 1, "x"), PAGE_COLUMNS); CHECK_EQ(page_text(&p, 0, 0, 1, "\xc3"), 1);
    CHECK_EQ(page_text(&p, 0, 0, 1, "ab\ncd"), 2);
    for (int i = 0; i < PAGE_WIDTH; ++i) { CHECK_EQ(memory[i], 0x12345678); CHECK_EQ(p.pixels[n + (size_t)i], 0x12345678); }
    puts("page: ok"); return 0;
}
