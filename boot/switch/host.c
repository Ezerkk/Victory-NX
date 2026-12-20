/* SPDX-License-Identifier: GPL-2.0-or-later
 * The program's memory is memory on demand: pages get something behind them when they are first used. The buttons are
 * the ones in the same places of a PS4 gamepad, as in switch/source/hle_pad.c of OlympusPort, by KaueSantosOFC. */
#include "../boot.h"
#include "../../switch/demand.h"
#include <switch.h>

void *host_reserve(size_t size) { return demand_reserve(size); }
bool host_commit(void *start, size_t size) { (void)start; (void)size; return true; }
void host_forget(void *start, size_t size) {
    /* Whole chunks go back to the system. The ends are in chunks that others may be using: there, zeros. */
    const uintptr_t from = (uintptr_t)start, to = from + size;
    const uintptr_t first = (from + DEMAND_CHUNK - 1) & ~(uintptr_t)(DEMAND_CHUNK - 1), last = to & ~(uintptr_t)(DEMAND_CHUNK - 1);
    if (first >= last) { memset(start, 0, size); return; }
    memset(start, 0, first - from);
    if (!demand_release((void *)first, last - first)) memset((void *)first, 0, last - first);
    memset((void *)last, 0, to - last);
}

static uint8_t stick(s32 value) { /* a little off the middle is the middle */
    if (value > -3000 && value < 3000) return 128;
    const s32 result = 128 + value * 128 / 32767;
    return (uint8_t)(result < 0 ? 0 : result > 255 ? 255 : result);
}
void host_pad(HostPad *pad) {
    static const struct { u64 here; uint32_t there; } buttons[] = {
        {HidNpadButton_B, PAD_CROSS}, {HidNpadButton_A, PAD_CIRCLE}, {HidNpadButton_Y, PAD_SQUARE}, {HidNpadButton_X, PAD_TRIANGLE},
        {HidNpadButton_L, PAD_L1}, {HidNpadButton_R, PAD_R1}, {HidNpadButton_ZL, PAD_L2}, {HidNpadButton_ZR, PAD_R2},
        {HidNpadButton_StickL, PAD_L3}, {HidNpadButton_StickR, PAD_R3}, {HidNpadButton_Plus, PAD_OPTIONS}, {HidNpadButton_Minus, PAD_TOUCH},
        {HidNpadButton_Up, PAD_UP}, {HidNpadButton_Down, PAD_DOWN}, {HidNpadButton_Left, PAD_LEFT}, {HidNpadButton_Right, PAD_RIGHT}};
    static Mutex lock;
    static PadState state;
    static bool ready;
    mutexLock(&lock);
    if (!ready) padInitializeDefault(&state); /* who has the window called padConfigureInput */
    ready = true;
    padUpdate(&state);
    const u64 pressed = padGetButtons(&state);
    const HidAnalogStickState left = padGetStickPos(&state, 0), right = padGetStickPos(&state, 1);
    mutexUnlock(&lock);
    for (size_t i = 0; i < sizeof buttons / sizeof *buttons; ++i) if (pressed & buttons[i].here) pad->buttons |= buttons[i].there;
    pad->sticks[0] = stick(left.x);
    pad->sticks[1] = stick(-left.y); /* down is more */
    pad->sticks[2] = stick(right.x);
    pad->sticks[3] = stick(-right.y);
}
