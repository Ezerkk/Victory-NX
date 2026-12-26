/* SPDX-License-Identifier: GPL-2.0-or-later
 * The program's memory is memory on demand: pages get something behind them when they are first used. The buttons are
 * the ones in the same places of a PS4 gamepad, as in switch/source/hle_pad.c of OlympusPort, by KaueSantosOFC. */
#include "../boot.h"
#include "../../switch/demand.h"
#include "cores.h"
#include "profile.h"
#include <stdio.h>
#include <stdlib.h>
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

size_t host_used(void) { return demand_stats().committed; }

/* Without this, all the threads stay in one core. Who is ready goes to any free core that its mask allows. First the
 * ones that sleep most of the time: sound and files, which the PS4 also puts first, and this folder's own. Then the busy
 * ones, which profile_report finds (cores.h), with those that the PS4 puts before the usual 700: who loads files for the program
 * may not wait for all the busy ones to stop. With them go the ones that help the first thread (701 to 704). The rest take turns after them. In the fights of the game that left the
 * first thread 2 ms by frame ready and without a core; with the busy ones among the rest, 5 (23/12/2026). */
uint64_t host_thread(int priority, const char *name) {
    static uint32_t count;
    static bool told;
    u64 cores = 0;
    svcGetInfo(&cores, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0);
    if (!__atomic_exchange_n(&told, true, __ATOMIC_RELAXED)) printf("núcleos permitidos: %#llx\n", (unsigned long long)cores);
    if (cores) {
        s32 core = (s32)(__atomic_fetch_add(&count, 1, __ATOMIC_RELAXED) % 4);
        while (!(cores >> core & 1)) core = (core + 1) % 64;
        svcSetThreadCoreMask(CUR_THREAD_HANDLE, core, (u32)cores);
    }
    const bool helper = priority > 700 && priority < 705;
    svcSetThreadPriority(CUR_THREAD_HANDLE, priority <= 500 ? FIRST_PRIORITY : priority < 700 || helper ? HELPER_PRIORITY : USUAL_PRIORITY);
    profile_thread(threadGetCurHandle(), name, helper);
    return threadGetCurHandle();
}
uint64_t host_thread_time(uint64_t thread) {
    u64 ticks = 0;
    return R_SUCCEEDED(svcGetInfo(&ticks, InfoType_ThreadTickCount, (Handle)thread, TickCountInfo_Total)) ? armTicksToNs(ticks) : 0;
}

/* The sound goes in small parts, some of them waiting in line. They have to be whole pages: the system takes them. The
 * line follows switch/source/hle_audio.c of OlympusPort, by KaueSantosOFC. */
enum { SOUND_PARTS = 4, SOUND_FRAMES = 256 };
static Mutex sound_lock;
static bool sound_open;
static u8 *sound_memory;
static AudioOutBuffer sound_parts[SOUND_PARTS];
static bool sound_waiting[SOUND_PARTS];
bool host_sound_start(void) {
    mutexLock(&sound_lock);
    if (!sound_open && R_SUCCEEDED(audoutInitialize())) {
        sound_memory = aligned_alloc(0x1000, SOUND_PARTS * 0x1000);
        sound_open = sound_memory && R_SUCCEEDED(audoutStartAudioOut());
        memset(sound_waiting, 0, sizeof sound_waiting);
        if (!sound_open) {
            audoutExit();
            free(sound_memory);
        }
    }
    const bool result = sound_open;
    mutexUnlock(&sound_lock);
    return result;
}
void host_sound_play(const int16_t *samples, uint32_t frames) {
    mutexLock(&sound_lock);
    int part = 0;
    /* If nothing ends in a while the console may be asleep: what came is thrown away, so that no one waits for ever */
    for (int tries = 0; sound_open && tries < 2; ++tries) {
        AudioOutBuffer *ended = NULL;
        u32 count = 0;
        while (R_SUCCEEDED(audoutGetReleasedAudioOutBuffer(&ended, &count)) && count && ended) sound_waiting[ended - sound_parts] = false;
        for (part = 0; part < SOUND_PARTS && sound_waiting[part]; ++part) {}
        if (part < SOUND_PARTS || tries) break;
        if (R_SUCCEEDED(audoutWaitPlayFinish(&ended, &count, 100000000)) && count && ended) sound_waiting[ended - sound_parts] = false;
    }
    if (sound_open && part < SOUND_PARTS && frames <= SOUND_FRAMES) {
        u8 *memory = sound_memory + part * 0x1000;
        memcpy(memory, samples, frames * 2 * sizeof *samples);
        sound_parts[part] = (AudioOutBuffer){.buffer = memory, .buffer_size = 0x1000, .data_size = frames * 2 * sizeof *samples};
        sound_waiting[part] = R_SUCCEEDED(audoutAppendAudioOutBuffer(&sound_parts[part]));
        if (!sound_waiting[part]) svcSleepThread(5000000);
    }
    const bool open = sound_open;
    mutexUnlock(&sound_lock);
    if (!open) svcSleepThread(5000000); /* it was closed while the program goes on */
}
void host_sound_stop(void) {
    mutexLock(&sound_lock);
    if (sound_open) {
        audoutStopAudioOut();
        audoutExit(); /* before its memory goes away */
        free(sound_memory);
    }
    sound_open = false;
    mutexUnlock(&sound_lock);
}

static uint8_t stick(s32 value) { /* a little off the middle is the middle */
    if (value > -3000 && value < 3000) return 128;
    const s32 result = 128 + value * 128 / 32767;
    return (uint8_t)(result < 0 ? 0 : result > 255 ? 255 : result);
}
static Mutex pad_lock;
static bool pad_ended;
static enum { PLAYS, WAITS, HELD } pad_held; /* waits: the menu closed, and its buttons are still down */
void host_pad_hold(bool held) {
    mutexLock(&pad_lock);
    if (held) pad_held = HELD;
    else if (pad_held == HELD) pad_held = WAITS;
    mutexUnlock(&pad_lock);
}
void host_pad_stop(void) { /* who has main() closes the controllers when it returns, with the program's threads still there */
    mutexLock(&pad_lock);
    pad_ended = true;
    mutexUnlock(&pad_lock);
}
void host_pad(HostPad *pad) {
    static const struct { u64 here; uint32_t there; } buttons[] = {
        {HidNpadButton_B, PAD_CROSS}, {HidNpadButton_A, PAD_CIRCLE}, {HidNpadButton_Y, PAD_SQUARE}, {HidNpadButton_X, PAD_TRIANGLE},
        {HidNpadButton_L, PAD_L1}, {HidNpadButton_R, PAD_R1}, {HidNpadButton_ZL, PAD_L2}, {HidNpadButton_ZR, PAD_R2},
        {HidNpadButton_StickL, PAD_L3}, {HidNpadButton_StickR, PAD_R3}, {HidNpadButton_Plus, PAD_OPTIONS}, {HidNpadButton_Minus, PAD_TOUCH},
        {HidNpadButton_Up, PAD_UP}, {HidNpadButton_Down, PAD_DOWN}, {HidNpadButton_Left, PAD_LEFT}, {HidNpadButton_Right, PAD_RIGHT}};
    static PadState state;
    static bool ready;
    mutexLock(&pad_lock);
    if (pad_ended) {
        mutexUnlock(&pad_lock);
        return;
    }
    if (!ready) padInitializeDefault(&state); /* who has the window called padConfigureInput */
    ready = true;
    padUpdate(&state);
    const u64 pressed = padGetButtons(&state);
    const HidAnalogStickState left = padGetStickPos(&state, 0), right = padGetStickPos(&state, 1);
    if (pad_held == WAITS && !pressed) pad_held = PLAYS;
    const bool held = pad_held != PLAYS;
    mutexUnlock(&pad_lock);
    if (held) return; /* as if nothing was touched */
    for (size_t i = 0; i < sizeof buttons / sizeof *buttons; ++i) if (pressed & buttons[i].here) pad->buttons |= buttons[i].there;
    pad->sticks[0] = stick(left.x);
    pad->sticks[1] = stick(-left.y); /* down is more */
    pad->sticks[2] = stick(right.x);
    pad->sticks[3] = stick(-right.y);
}
