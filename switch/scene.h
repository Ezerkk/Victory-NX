/* SPDX-License-Identifier: GPL-2.0-or-later
 * A picture that moves, for the test of the frame generator (test_frames.c): where everything is at any half frame is known,
 * so the frame between two others can be compared with the true one. No system or video card here, so that the PC has it too. */
#ifndef VICTORY_SCENE_H
#define VICTORY_SCENE_H
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

enum { SCENE_SIDE = 512 }; /* of the drawing that repeats, a power of 2 */
/* The background moves 6 and 2 pixels in each half of a frame, and the ball 10 to the other side */
enum { SCENE_RIGHT = 6, SCENE_DOWN = 2, SCENE_BALL = -10, SCENE_RADIUS = 90 };

static inline uint32_t scene_random(uint32_t x, uint32_t y, uint32_t what) {
    uint32_t n = x * 374761393u + y * 668265263u + what * 2246822519u;
    n = (n ^ n >> 13) * 1274126177u;
    return n ^ n >> 16;
}
/* Soft spots of three sizes, which repeat without an edge */
static inline void scene_drawing(uint32_t *to) {
    static const int sizes[3] = {64, 16, 4};
    static const float weights[3] = {0.5f, 0.32f, 0.18f};
    for (int y = 0; y < SCENE_SIDE; ++y)
        for (int x = 0; x < SCENE_SIDE; ++x) {
            uint32_t color = 0xff000000;
            for (uint32_t c = 0; c < 3; ++c) {
                float sum = 0;
                for (int s = 0; s < 3; ++s) {
                    const int size = sizes[s], many = SCENE_SIDE / size, i = x / size, j = y / size;
                    const float u = (float)(x % size) / (float)size, v = (float)(y % size) / (float)size;
#define SPOT(a, b) ((float)(scene_random((uint32_t)((a) % many), (uint32_t)((b) % many), c * 3 + (uint32_t)s) & 255))
                    sum += weights[s] * ((SPOT(i, j) * (1 - u) + SPOT(i + 1, j) * u) * (1 - v) + (SPOT(i, j + 1) * (1 - u) + SPOT(i + 1, j + 1) * u) * v);
#undef SPOT
                }
                color |= (uint32_t)sum << (8 * c);
            }
            to[y * SCENE_SIDE + x] = color;
        }
}
/* What stays where it is, as the life of who fights: two bars with thin stripes at the top, and small squares as letters below */
static inline bool scene_fixed(int x, int y, int width, int height, uint32_t *color) {
    const int middle = width / 2, bar = height / 30, top = height / 24;
    if (y >= top && y < top + bar && abs(x - middle) > 60 && abs(x - middle) < middle - 60) {
        *color = (x + y) % 8 < 3 ? 0xff20e0ff : 0xff1040c0;
        return true;
    }
    if (y >= height - 60 && y < height - 40 && abs(x - middle) < 200 && scene_random((uint32_t)x / 3, (uint32_t)y / 3, 99) & 1) {
        *color = 0xffffffff;
        return true;
    }
    return false;
}
/* half: the time, in halves of a frame */
static inline void scene_draw(uint32_t *to, const uint32_t *drawing, int width, int height, int half) {
    const int ball_x = width / 2 + 60 + SCENE_BALL * half, ball_y = height / 2;
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            uint32_t *const pixel = to + y * width + x;
            if (scene_fixed(x, y, width, height, pixel)) continue;
            const int dx = x - ball_x, dy = y - ball_y;
            if (dx * dx + dy * dy < SCENE_RADIUS * SCENE_RADIUS) *pixel = drawing[((dy + 256) & (SCENE_SIDE - 1)) * SCENE_SIDE + ((dx + 256) & (SCENE_SIDE - 1))] ^ 0x00a0ff40;
            else *pixel = drawing[((y - SCENE_DOWN * half) & (SCENE_SIDE - 1)) * SCENE_SIDE + ((x - SCENE_RIGHT * half) & (SCENE_SIDE - 1))];
        }
}
/* How close two pictures are, in dB: more is better, and 99 is the same. only: 0 all, 1 what is fixed, 2 what moves */
static inline double scene_close(const uint32_t *a, const uint32_t *b, int width, int height, int only) {
    uint64_t sum = 0, count = 0;
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            uint32_t unused;
            if (only && scene_fixed(x, y, width, height, &unused) != (only == 1)) continue;
            const uint32_t p = a[y * width + x], q = b[y * width + x];
            for (int c = 0; c < 24; c += 8) {
                const int difference = (int)(p >> c & 255) - (int)(q >> c & 255);
                sum += (uint64_t)(difference * difference);
            }
            count += 3;
        }
    return !sum || !count ? 99 : 10 * log10(65025.0 * (double)count / (double)sum);
}
/* The largest difference of a color of a pixel */
static inline int scene_worst(const uint32_t *a, const uint32_t *b, int width, int height) {
    int worst = 0;
    for (int i = 0; i < width * height; ++i)
        for (int c = 0; c < 24; c += 8) {
            const int difference = abs((int)(a[i] >> c & 255) - (int)(b[i] >> c & 255));
            if (difference > worst) worst = difference;
        }
    return worst;
}
#endif
