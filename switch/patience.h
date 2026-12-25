/* SPDX-License-Identifier: GPL-2.0-or-later
 * How long the system waits before it closes a program that made the video card stop: 7 to 9 seconds if nothing is asked.
 * An application may ask for more, from 11.0.0 on (https://switchbrew.org/wiki/Applet_Manager_services), but the most
 * is not written anywhere: a day is refused as an invalid parameter (0x3f480, in 22.5.0). So this looks for it. */
#ifndef VICTORY_PATIENCE_H
#define VICTORY_PATIENCE_H

/* The most seconds that `ask` accepts, up to `most`, and 0 if none. The last one it accepts is the one it returns */
static inline unsigned patience_find(int (*ask)(unsigned seconds), unsigned most) {
    if (ask(most)) return most;
    unsigned good = 0, bad = most;
    while (bad - good > 1) {
        const unsigned middle = good + (bad - good) / 2;
        if (ask(middle)) good = middle; else bad = middle;
    }
    return good;
}

#ifdef __SWITCH__
#include <switch.h>
static Result patience_refused; /* the last answer that was not a yes */
static int patience_ask(unsigned seconds) {
    const Result result = appletSetDelayTimeToAbortOnGpuError(seconds * 1000000000ull);
    if (R_FAILED(result)) patience_refused = result;
    return R_SUCCEEDED(result);
}
static inline unsigned patience_start(void) { return patience_find(patience_ask, 86400); }
#endif
#endif
