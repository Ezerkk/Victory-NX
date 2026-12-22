/* SPDX-License-Identifier: GPL-2.0-or-later
 * The arithmetic of the sound: what the ports of the program hold becomes two channels, added together. */
#ifndef VICTORY_MIX_H
#define VICTORY_MIX_H
#include <stdbool.h>
#include <stdint.h>

enum { MIX_FORMATS = 8 };
int mix_channels(uint32_t format); /* of libSceAudioOut: 1, 2 or 8 */
/* The samples of a port, in its format, in two channels where 1 is the loudest. Gives the loudest one of them. */
float mix_down(float *stereo, const void *samples, uint32_t format, uint32_t frames);
/* Several ports together may pass of 1. The limiter lowers all of it at once, and brings it back slowly: without it, the
 * loudest parts would be cut, which is heard as noise. It starts with 1. */
void mix_finish(int16_t *out, const float *stereo, uint32_t frames, float *limiter);
#endif
