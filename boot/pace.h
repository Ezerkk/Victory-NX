/* SPDX-License-Identifier: GPL-2.0-or-later
 * Where the time of each frame goes, for the two threads that make one: the main one and the one that sends the frames to
 * the video card. An average of 15 seconds hides it: a thread that sleeps in the frames that are early is only keeping the
 * pace, and one that sleeps in the ones that are late is waiting for somebody. So the frames are told apart by how long
 * they took. Each thread writes only its own; who tells reads without a lock, and may miss a frame. */
#ifndef PACE_H
#define PACE_H
#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum { PACE_SLEEP, PACE_FLAG, PACE_OTHER, PACE_WORK, PACE_REST, PACE_PARTS, PACE_KINDS = 5, PACE_SITES = 6 };
typedef struct { uint64_t count, time, parts[PACE_PARTS]; } PaceKind;
typedef struct { uint64_t place, count, asked, got; } PaceSite;
typedef struct {
    uint64_t waited[PACE_WORK]; /* in all: asleep, in event flags and in the rest */
    uint64_t frame, since, work, before[PACE_WORK]; /* the last one that was seen, and what there was when it ended */
    uint64_t with_other[2]; /* asleep, when the other thread was working and when it was not */
    PaceKind kinds[PACE_KINDS];
    PaceSite sites[PACE_SITES]; /* of the program, that ask to sleep. The last one takes the rest. */
} Pace;
static const uint64_t pace_ends[PACE_KINDS] = {31000000, 35000000, 40000000, 50000000, UINT64_MAX};

/* `frame`: how many there were until now. True: another one ended. `work`: what the thread worked in all, in ns. */
static inline int pace_ended(const Pace *p, uint64_t frame) { return frame != p->frame; }
static inline void pace_frame(Pace *p, uint64_t frame, uint64_t now, uint64_t work) {
    if (p->since && frame == p->frame + 1) { /* only what is one frame */
        const uint64_t time = now - p->since;
        PaceKind *k = p->kinds;
        while (time >= pace_ends[k - p->kinds]) ++k;
        uint64_t known = 0;
        for (int i = 0; i < PACE_REST; ++i) {
            const uint64_t part = i == PACE_WORK ? work - p->work : p->waited[i] - p->before[i];
            k->parts[i] += part;
            known += part;
        }
        k->parts[PACE_REST] += time > known ? time - known : 0; /* ready, without a core */
        k->time += time;
        ++k->count;
    }
    p->frame = frame;
    p->since = now;
    p->work = work;
    memcpy(p->before, p->waited, sizeof p->before);
}
static inline void pace_slept(Pace *p, uint64_t place, uint64_t asked, uint64_t got, int other_works) {
    int i = 0;
    while (i < PACE_SITES - 1 && p->sites[i].count && p->sites[i].place != place) ++i;
    p->sites[i].place = place;
    ++p->sites[i].count;
    p->sites[i].asked += asked;
    p->sites[i].got += got;
    p->with_other[!other_works] += got;
}

/* What changed since `told`, which becomes what there is now */
static inline void pace_tell(const char *name, const Pace *p, Pace *told) {
    static const char *const kinds[PACE_KINDS] = {"até 31", "31 a 35", "35 a 40", "40 a 50", "mais de 50"};
    const Pace now = *p;
    uint64_t frames = 0;
    for (int i = 0; i < PACE_KINDS; ++i) frames += now.kinds[i].count - told->kinds[i].count;
    if (frames) {
        printf("quadros de '%s', em ms:", name);
        for (int i = 0; i < PACE_KINDS; ++i) {
            const uint64_t count = now.kinds[i].count - told->kinds[i].count;
            if (!count) continue;
            double part[PACE_PARTS];
            for (int k = 0; k < PACE_PARTS; ++k) part[k] = (double)(now.kinds[i].parts[k] - told->kinds[i].parts[k]) / 1e6 / (double)count;
            printf(" %llu de %s (%.1f: trabalha %.1f, dorme %.1f, espera avisos %.1f e o resto %.1f, sem núcleo %.1f);", (unsigned long long)count, kinds[i],
                   (double)(now.kinds[i].time - told->kinds[i].time) / 1e6 / (double)count, part[PACE_WORK], part[PACE_SLEEP], part[PACE_FLAG], part[PACE_OTHER], part[PACE_REST]);
        }
        printf("\n");
        const double each = 1e-6 / (double)frames;
        if (now.waited[PACE_SLEEP] != told->waited[PACE_SLEEP]) {
            printf("sonos de '%s', em ms por quadro: %.1f com a outra trabalhando, %.1f com ela parada;", name,
                   (double)(now.with_other[0] - told->with_other[0]) * each, (double)(now.with_other[1] - told->with_other[1]) * each);
            for (int i = 0; i < PACE_SITES; ++i) {
                const uint64_t count = now.sites[i].count - told->sites[i].count;
                if (count) printf(" em %#llx %.2f vezes, pede %.2f e dorme %.2f;", (unsigned long long)now.sites[i].place, (double)count / (double)frames,
                                  (double)(now.sites[i].asked - told->sites[i].asked) * each, (double)(now.sites[i].got - told->sites[i].got) * each);
            }
            printf("\n");
        }
    }
    *told = now;
}
#endif
