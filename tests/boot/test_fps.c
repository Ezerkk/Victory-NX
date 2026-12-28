/* SPDX-License-Identifier: GPL-2.0-or-later
 * The frames per second as Status Monitor reads them (boot/fps.h): from the memory, by the place of each byte */
#include "../../boot/fps.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#define CHECK(what) do { if (!(what)) { printf("test_fps.c:%d: %s\n", __LINE__, #what); exit(1); } } while (0)
enum { HZ = 19200000 };
static _Alignas(16) unsigned char memory[FPS_MEMORY];

static float shown(size_t at) { /* what goes to the screen: a second over the average of the last 10 frames */
    float sum = 0;
    for (int i = 0; i < 10; ++i) {
        uint32_t ticks;
        memcpy(&ticks, memory + at + 15 + 4 * i, 4);
        sum += (float)ticks;
    }
    return HZ / (sum / 10);
}

int main(void) {
    CHECK(!fps_find(memory));
    memset(memory + 312, 0xaa, sizeof(FpsBlock)); /* somebody else had it before */
    volatile FpsBlock *const block = fps_make(memory + 312);
    CHECK(fps_find(memory) == block && !memcmp(memory + 312, "SPF\0\0", 5) && memory[312 + 173] == 0xff && !memory[312 + 172] && !memory[312 + 174] && !memory[312 + 309]);

    FpsClock clock = {0};
    uint64_t now = 12345;
    fps_frame(block, &clock, now, HZ); /* only the start of the next one */
    CHECK(memory[312 + 9] == 1 && !block->ticks[0] && !block->fps);
    for (int i = 0; i < 100; ++i) fps_frame(block, &clock, now += HZ / 25, HZ);
    CHECK(memory[312 + 4] == 25 && fabsf(shown(312) - 25) < .1f && fabsf(block->average - 25) < .1f);
    uint64_t frames;
    memcpy(&frames, memory + 312 + 165, 8);
    CHECK(frames == 101);
    for (int i = 0; i < 100; ++i) { /* with the generated ones, which do not always come in the middle */
        fps_frame(block, &clock, now += HZ / 80, HZ);
        fps_frame(block, &clock, now += HZ / 25 - HZ / 80, HZ);
    }
    CHECK(block->fps == 50 && fabsf(shown(312) - 50) < .1f);

    uint16_t sizes[48], same[48] = {1280, 720, 1, [24] = 1280, 720, 1};
    fps_size(block, 1280, 720);
    memcpy(sizes, memory + 312 + 60, sizeof sizes);
    CHECK(!memcmp(sizes, same, sizeof sizes) && memory[312 + 14] == 4); /* it is shown from 1 on */
    memset(memory + 312 + 64, 0xff, 2); /* the question of who reads the resolution, and what it waits for */
    fps_size(block, 0, 0);              /* not known: the last one stays */
    CHECK(memory[312 + 64] == 0xff);
    fps_size(block, 1920, 1080);
    memcpy(sizes, memory + 312 + 60, sizeof sizes);
    CHECK(sizes[0] == 1920 && sizes[1] == 1080 && sizes[2] == 1 && sizes[24] == 1920 && !sizes[3] && !sizes[27]);

    block->alive = false; /* the question of who reads */
    fps_frame(block, &clock, now += HZ / 60, HZ);
    CHECK(memory[312 + 9] == 1);
    fps_frame(block, &clock, now += 300ull * HZ, HZ); /* the console slept */
    CHECK(!block->fps && block->average > 0);
    for (int i = 0; i < 1000; ++i) fps_frame(block, &clock, ++now, HZ);
    CHECK(isfinite(block->average));

    memset(memory, 0, sizeof memory);
    fps_make(memory + FPS_MEMORY - 312);
    CHECK(fps_find(memory));
    memset(memory, 0, sizeof memory);
    memcpy(memory + FPS_MEMORY - 4, "SPF", 4); /* a block does not fit there */
    CHECK(!fps_find(memory));
    memset(memory, 0, sizeof memory);
    fps_make(memory); /* the screen's rate would go over this one */
    CHECK(!fps_find(memory));
    fps_make(memory + FPS_START);
    memory[1] = 60;
    CHECK(fps_find(memory) == (volatile FpsBlock *)(memory + FPS_START));
    puts("quadros por segundo para o Status Monitor: certo");
    return 0;
}
