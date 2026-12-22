/* SPDX-License-Identifier: GPL-2.0-or-later
 * How 8 channels become 2 follows sink_play in switch/source/hle_audio.c of OlympusPort, by KaueSantosOFC. */
#include "mix.h"

static const uint8_t channels[MIX_FORMATS] = {1, 2, 8, 1, 2, 8, 8, 8}; /* from the 4th on, floats, but the 7th */
int mix_channels(uint32_t format) { return channels[format % MIX_FORMATS]; }

static float size_of(float value) { return value < 0 ? -value : value; }
float mix_down(float *stereo, const void *samples, uint32_t format, uint32_t frames) {
    const int count = mix_channels(format);
    const bool floats = format >= 3 && format != 6;
    float loudest = 0;
    for (uint32_t i = 0; i < frames; ++i) {
        float c[8] = {0};
        for (int k = 0; k < count; ++k)
            c[k] = floats ? ((const float *)samples)[i * count + k] : (float)((const int16_t *)samples)[i * count + k] / 32768;
        float left = c[0], right = c[count > 1];
        if (count == 8) { /* front, front, center, the low one (which small speakers do not have), and the ones of the back and the sides */
            left += .7f * c[2] + .5f * (c[4] + c[6]);
            right += .7f * c[2] + .5f * (c[5] + c[7]);
        }
        if (!(size_of(left) < 1000 && size_of(right) < 1000)) left = right = 0; /* not a sound, or not a number */
        stereo[2 * i] = left;
        stereo[2 * i + 1] = right;
        if (size_of(left) > loudest) loudest = size_of(left);
        if (size_of(right) > loudest) loudest = size_of(right);
    }
    return loudest;
}

void mix_finish(int16_t *out, const float *stereo, uint32_t frames, float *limiter) {
    const float back = 1.f / 9600; /* a fifth of a second */
    for (uint32_t i = 0; i < frames; ++i) {
        const float left = stereo[2 * i], right = stereo[2 * i + 1];
        const float loudest = size_of(left) > size_of(right) ? size_of(left) : size_of(right), most = loudest > 1 ? 1 / loudest : 1;
        *limiter += (1 - *limiter) * back;
        if (*limiter > most) *limiter = most;
        out[2 * i] = (int16_t)(left * *limiter * 32767);
        out[2 * i + 1] = (int16_t)(right * *limiter * 32767);
    }
}
