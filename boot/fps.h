/* SPDX-License-Identifier: GPL-2.0-or-later
 * The frames per second for Status Monitor and the other overlays, which read them in a block of the memory that the SaltyNX
 * module shares. SaltyNX makes the block of the games it goes into, which are the ones of the shop: here the program makes its
 * own. The layout is the one that Status Monitor reads (masagrator and ppkantorski, GPL-2.0): docs/CREDITOS.md. */
#ifndef FPS_H
#define FPS_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* The first 4 bytes are not for blocks: SaltyNX writes how many times a second the screen changes in the second one */
enum { FPS_MAGIC = 0x465053, FPS_MEMORY = 0x1000, FPS_START = 4, FPS_TICKS = 10 };
typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint8_t fps; /* of the last whole second */
    float average;
    bool alive; /* who reads makes it false, and waits for the next frame to make it true */
    uint8_t settings[5];
    uint32_t ticks[FPS_TICKS]; /* how long the last frames took */
    uint8_t others[110];       /* what the overlays ask of SaltyNX, which nobody does here */
    uint64_t frames;
    int8_t buffers;
    uint8_t counters[136];
} FpsBlock;
_Static_assert(offsetof(FpsBlock, ticks) == 15 && offsetof(FpsBlock, frames) == 165 && sizeof(FpsBlock) == 310, "FpsBlock");

/* The block of the last time the program ran is still there: SaltyNX only cleans the memory for the games it goes into */
static inline volatile FpsBlock *fps_find(void *memory) {
    for (size_t at = FPS_START; at + sizeof(FpsBlock) <= FPS_MEMORY; at += 4) {
        uint32_t magic;
        memcpy(&magic, (char *)memory + at, sizeof magic);
        if (magic == FPS_MAGIC) return (volatile FpsBlock *)((char *)memory + at);
    }
    return NULL;
}
static inline volatile FpsBlock *fps_make(void *place) {
    volatile FpsBlock *const block = (volatile FpsBlock *)memset(place, 0, sizeof(FpsBlock));
    block->buffers = -1;
    block->magic = FPS_MAGIC;
    return block;
}

typedef struct { uint64_t last, second, average; unsigned count, next; } FpsClock;
/* An image went to the screen at `now`, in ticks of which a second has `hz` */
static inline void fps_frame(volatile FpsBlock *block, FpsClock *clock, uint64_t now, uint64_t hz) {
    if (!clock->last) clock->second = now;
    else {
        const uint64_t took = now - clock->last;
        block->ticks[clock->next] = took > UINT32_MAX ? UINT32_MAX : (uint32_t)took;
        clock->next = (clock->next + 1) % FPS_TICKS;
        clock->average = clock->average ? (9 * clock->average + took) / 10 : took;
        if (clock->average) block->average = (float)hz / (float)clock->average;
        ++clock->count;
        if (now - clock->second >= hz) {
            const uint64_t fps = (clock->count * hz + (now - clock->second) / 2) / (now - clock->second);
            block->fps = fps > 254 ? 254 : (uint8_t)fps;
            clock->count = 0;
            clock->second = now;
        }
    }
    clock->last = now;
    block->frames = block->frames + 1;
    block->alive = true;
}
#endif
