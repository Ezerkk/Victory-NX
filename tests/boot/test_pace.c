/* SPDX-License-Identifier: GPL-2.0-or-later
 * Frames whose parts are known, told apart by how long they took (boot/pace.h) */
#include "../../boot/pace.h"
#include <stdlib.h>
#define CHECK(what) do { if (!(what)) { printf("test_pace.c:%d: %s\n", __LINE__, #what); exit(1); } } while (0)
#define MS UINT64_C(1000000)

int main(void) {
    static Pace p, told;
    uint64_t now = 5 * MS, work = 7 * MS;
    pace_frame(&p, 1, now, work); /* only the start of the next one */
    for (int i = 0; i < PACE_KINDS; ++i) CHECK(!p.kinds[i].count);
    static const unsigned frames[][5] = {{30, 20, 8, 1, 1}, {33, 25, 6, 0, 2}, {34, 30, 1, 1, 0}, {42, 30, 7, 2, 1}, {90, 80, 0, 0, 0}}; /* all, work, asleep, flags, the rest */
    uint64_t number = 1;
    for (int i = 0; i < 5; ++i) {
        const unsigned *f = frames[i];
        CHECK(!pace_ended(&p, number) && pace_ended(&p, number + 1));
        pace_slept(&p, 0x100 + (uint64_t)i % 2, f[2] * MS / 2, f[2] * MS, i == 0);
        p.waited[PACE_SLEEP] += f[2] * MS;
        p.waited[PACE_FLAG] += f[3] * MS;
        p.waited[PACE_OTHER] += f[4] * MS;
        pace_frame(&p, ++number, now += f[0] * MS, work += f[1] * MS);
    }
    CHECK(p.kinds[0].count == 1 && p.kinds[1].count == 2 && !p.kinds[2].count && p.kinds[3].count == 1 && p.kinds[4].count == 1);
    CHECK(p.kinds[0].time == 30 * MS && p.kinds[0].parts[PACE_WORK] == 20 * MS && p.kinds[0].parts[PACE_REST] == 0);
    CHECK(p.kinds[1].parts[PACE_SLEEP] == 7 * MS && p.kinds[1].parts[PACE_REST] == 2 * MS && p.kinds[1].parts[PACE_OTHER] == 2 * MS);
    CHECK(p.kinds[3].parts[PACE_FLAG] == 2 * MS && p.kinds[3].parts[PACE_REST] == 2 * MS && p.kinds[4].parts[PACE_REST] == 10 * MS);
    CHECK(p.with_other[0] == 8 * MS && p.with_other[1] == 14 * MS);
    CHECK(p.sites[0].place == 0x100 && p.sites[0].count == 3 && p.sites[1].count == 2 && !p.sites[2].count && p.sites[0].asked * 2 == p.sites[0].got);
    pace_frame(&p, number + 2, now + 60 * MS, work); /* two frames at once: nobody knows what is of each */
    CHECK(p.kinds[4].count == 1);
    for (uint64_t i = 0; i < 20; ++i) pace_slept(&p, 0x900 + i, 1, 1, 0);
    CHECK(p.sites[PACE_SITES - 1].count == 17);
    pace_tell("teste", &p, &told);
    CHECK(!memcmp(&p, &told, sizeof p));
    puts("quadros separados pelo tempo: certo");
    return 0;
}
