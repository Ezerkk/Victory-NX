/* SPDX-License-Identifier: GPL-2.0-or-later
 * What is on the screen while the program loads, before its first image: the drawing of the icon (docs/imagens/icone.svg) and the
 * version. Portable, so tests/test_page.c runs on the PC. */
#ifndef VICTORY_OPENING_H
#define VICTORY_OPENING_H
#include <math.h>
#include <stdbool.h>
#include <string.h>
#include "../switch/page.h"

typedef struct { float x, y; } OpeningPoint;
/* How far from the edge of the shape, less than 0 inside it */
static inline float opening_distance(const OpeningPoint *p, int count, float x, float y) {
    float nearest = 1e9f, side = 1;
    for (int i = 0, j = count - 1; i < count; j = i++) {
        const float ex = p[j].x - p[i].x, ey = p[j].y - p[i].y, wx = x - p[i].x, wy = y - p[i].y;
        float along = (wx * ex + wy * ey) / (ex * ex + ey * ey);
        along = along < 0 ? 0 : along > 1 ? 1 : along;
        const float dx = wx - ex * along, dy = wy - ey * along;
        nearest = fminf(nearest, dx * dx + dy * dy);
        if ((p[i].y > y) != (p[j].y > y) && x < ex * wy / ey + p[i].x) side = -side;
    }
    return side * sqrtf(nearest);
}
static inline uint32_t opening_mix(uint32_t under, uint32_t over, float amount) {
    if (amount <= 0) return under;
    if (amount >= 1) return over;
    uint32_t mixed = 0xff000000u;
    for (int shift = 0; shift < 24; shift += 8) {
        const float a = (float)(under >> shift & 255), b = (float)(over >> shift & 255);
        mixed |= (uint32_t)(a + (b - a) * amount + 0.5f) << shift;
    }
    return mixed;
}
static inline void opening_line(Page *page, int row, uint32_t color, const char *text) { /* in the middle */
    int letters = 0;
    for (const char *t = text; *t; ++t) letters += (*t & 0xc0) != 0x80;
    page_text(page, letters < PAGE_COLUMNS ? (PAGE_COLUMNS - letters) / 2 : 0, row, color, text);
}
static inline void opening_draw(Page *page, const char *version, bool slow) {
    static const OpeningPoint letter[] = {{22, 42}, {92, 34}, {125, 134}, {178, 26}, {244, 18}, {136, 212}, {104, 216}},
        plate[] = {{150, 180}, {246, 180}, {234, 238}, {138, 238}},
        n[] = {{157, 225}, {164, 193}, {172, 193}, {180, 211}, {184, 193}, {192, 193}, {185, 225}, {177, 225}, {169, 207}, {165, 225}},
        x[] = {{192, 225}, {205, 208}, {199, 193}, {208, 193}, {212, 202}, {219, 193}, {229, 193}, {217, 208}, {223, 225}, {214, 225}, {210, 215}, {202, 225}};
#define AWAY(shape) opening_distance(shape, (int)(sizeof shape / sizeof *shape), px, py)
    enum { LEFT = 460, TOP = 130, SIZE = 360 }; /* of the icon, which has 256 points */
    const uint32_t dark = RGB(10, 10, 30), white = RGB(255, 255, 255);
    for (int j = 0; j < PAGE_HEIGHT; ++j)
        for (int i = 0; i < PAGE_WIDTH; ++i) {
            const float zoom = SIZE / 256.0f, px = (float)(i - LEFT) / zoom, py = (float)(j - TOP) / zoom;
            /* red at the left and blue at the right, darker away from the middle */
            const float light = 0.62f - 0.5f * fminf(1, hypotf((float)(i - PAGE_WIDTH / 2) / 760, (float)(j - PAGE_HEIGHT / 2) / 470));
            uint32_t color = opening_mix(RGB(20, 100, 220), RGB(214, 36, 38), (172 - py * 88 / 256 - px) * zoom);
            color = opening_mix(RGB(0, 0, 0), color, light);
            if (px > -12 && px < 268 && py > 0 && py < 256) {
                const float v = AWAY(letter), box = AWAY(plate);
                color = opening_mix(color, dark, (9 - v) * zoom);
                color = opening_mix(color, white, (3 - v) * zoom);
                const uint32_t gold = py < 117 ? opening_mix(RGB(255, 251, 230), RGB(255, 225, 74), (py - 18) / 99) : opening_mix(RGB(255, 225, 74), RGB(255, 154, 18), (py - 117) / 99);
                color = opening_mix(color, gold, 0.5f - v * zoom);
                color = opening_mix(color, dark, (3.5f - box) * zoom);
                color = opening_mix(color, white, 0.5f - box * zoom);
                color = opening_mix(color, dark, (-4 - box) * zoom);
                if (box < 0) color = opening_mix(color, white, 0.5f - fminf(AWAY(n), AWAY(x)) * zoom);
            }
            page->pixels[j * PAGE_WIDTH + i] = color;
        }
#undef AWAY
    opening_line(page, 22, white, version);
    opening_line(page, 24, RGB(200, 200, 215), "Abrindo o jogo...");
    if (slow) opening_line(page, 27, RGB(200, 200, 215), "Demorou? Aperte os dois analógicos juntos para ver o que está acontecendo");
}
#endif
