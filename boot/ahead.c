/* SPDX-License-Identifier: GPL-2.0-or-later
 * Working ahead. A program waits for the video card to end a frame before it prepares the next one, because it is going to
 * write again in the memory of the frame. On the PS4 that is short. Here what stands for the card takes as long as the
 * program, and one would work only after the other. But a program that has two places, and goes from one to the other, does
 * not touch the one of this frame until the next one is sent: it can be told of the end at the start (gpu.c).
 *
 * If it is so, only the program knows. So it is looked at: a few words of all that was read for a frame are read again when
 * the next one comes. After enough frames in a row where nothing changed the program is told early, and that goes on
 * being looked at, less often. When something changes it is over, and the next time takes twice as many frames.
 *
 * In a fight something changes in one frame now and then, once in 10,000: probably two frames in a row from the same place.
 * Learning again from the start made the game slow for 5 to 10 seconds because of that frame. So a change that comes after
 * a long time without any only takes a few frames, all of them looked at. */
#include "devices.h"

enum { MOST = 8192, WORDS = 16, ENOUGH = 64, MOST_ENOUGH = 4096, AGAIN = 8, LONG = 1024, SELDOM = 16, SHOWN = 8 };
typedef struct { uint64_t address, sum; uint32_t size; } Read;
static Read reads[MOST]; /* only of the thread of the graphics */
static unsigned count, in_a_row, enough = ENOUGH;
static uint64_t since; /* the frame when it began to be told early */
static bool on, looking = true;
static const void *place;
static struct { uint64_t frames, early, looked, changed, same_place, stopped; unsigned reads, changed_reads; } total;
static struct { uint64_t address; uint32_t size; } shown[SHOWN];

static uint64_t sum(uint64_t address, uint32_t size) {
    const uint8_t *const bytes = (const uint8_t *)(uintptr_t)address;
    const uint32_t step = size / WORDS > 8 ? size / WORDS & ~7u : 8;
    uint64_t result = size, word = 0;
    for (uint32_t i = 0; i < size; i += step) {
        memcpy(&word, bytes + i, size - i < 8 ? size - i : 8);
        result = (result ^ word) * UINT64_C(0x9e3779b97f4a7c15);
        result ^= result >> 29;
    }
    return result;
}
void ahead_read(uint64_t address, uint32_t size) {
    if (looking && size && count < MOST) reads[count++] = (Read){address, sum(address, size), size};
}

static void show(const Read *r) {
    int i = 0;
    while (i < SHOWN && shown[i].size && shown[i].address != r->address) ++i;
    if (i < SHOWN && !shown[i].size) shown[i].address = r->address, shown[i].size = r->size;
}
bool ahead_next(const void *commands) {
    unsigned changed = commands == place;
    total.same_place += changed;
    place = commands;
    ++total.frames;
    if (looking) {
        for (unsigned i = 0; i < count; ++i) {
            const Read *const r = &reads[i];
            if (guest_memory_has((const void *)(uintptr_t)r->address, r->size) && sum(r->address, r->size) == r->sum) continue;
            ++changed;
            show(r);
        }
        ++total.looked;
        total.reads = count;
    }
    if (changed) {
        ++total.changed;
        total.changed_reads = changed;
        in_a_row = 0;
        if (on) {
            ++total.stopped;
            if (total.frames - since >= LONG) enough = AGAIN;
            else if (enough < ENOUGH) enough = ENOUGH;
            else if (enough < MOST_ENOUGH) enough *= 2;
        }
        on = false;
    } else if (!on && ++in_a_row > enough) on = true, since = total.frames;
    count = 0;
    looking = !on || total.frames % SELDOM == 0;
    total.early += on;
    return on;
}

void ahead_report(void) {
    if (!total.frames) return;
    printf("adiantar o jogo: %s; %llu quadros adiantados de %llu; %llu olhados (%u leituras no último), %llu com mudança (%u no último; %llu do mesmo lugar que o anterior), parou %llu vezes, precisa de %u seguidos",
           on ? "sim" : "não", (unsigned long long)total.early, (unsigned long long)total.frames, (unsigned long long)total.looked, total.reads,
           (unsigned long long)total.changed, total.changed_reads, (unsigned long long)total.same_place, (unsigned long long)total.stopped, enough);
    for (int i = 0; i < SHOWN && shown[i].size; ++i) printf("%s %#llx (%u)", i ? "," : "; mudou:", (unsigned long long)shown[i].address, shown[i].size);
    printf("\n");
}
