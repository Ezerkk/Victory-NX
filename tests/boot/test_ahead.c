/* SPDX-License-Identifier: GPL-2.0-or-later
 * When a program is told early that a frame ended, when that stops, and how soon it comes back (boot/ahead.c) */
#include "../../boot/ahead.c"
#include <stdlib.h>
#define CHECK(what) do { if (!(what)) { printf("test_ahead.c:%d: %s\n", __LINE__, #what); exit(1); } } while (0)

bool guest_memory_has(const void *address, size_t size) { (void)address, (void)size; return true; }

static uint32_t places[2][64];
static unsigned at;
/* A frame from the other place, or from the same one. Its commands are written before it is sent, as a program does. */
static bool frame(bool same) {
    at ^= !same;
    if (!same) places[at][5] += 3;
    const bool early = ahead_next(places[at]);
    ahead_read((uintptr_t)places[at], sizeof places[at]);
    return early;
}
static unsigned until_early(void) { /* frames that are not told early, in a row */
    unsigned n = 0;
    while (!frame(false)) CHECK(++n < 10000);
    return n;
}
static void good(unsigned frames) { while (frames--) CHECK(frame(false)); }

int main(void) {
    frame(false);
    const unsigned first = until_early();
    CHECK(first >= 60 && first <= 70);
    good(5000);
    CHECK(!frame(true)); /* once, after a long time: it comes back at once */
    CHECK(until_early() <= 10);
    good(100);
    CHECK(!frame(true)); /* and soon again: it does not */
    const unsigned second = until_early();
    CHECK(second >= 60 && second <= 70);
    good(100);
    CHECK(!frame(true));
    const unsigned third = until_early();
    CHECK(third >= 124 && third <= 134);
    good(5000);
    CHECK(!frame(true));
    CHECK(until_early() <= 10);
    good(5000);
    bool told = true; /* the memory of a frame is written before the next one comes: seen in the ones that are looked at */
    for (int i = 0; i < 40 && told; ++i) places[at][4] += 1, told = frame(false);
    CHECK(!told);
    for (int i = 0; i < 300; ++i) { /* and never told early while it goes on */
        places[at][4] += 1;
        CHECK(!frame(false));
    }
    ahead_report();
    return 0;
}
