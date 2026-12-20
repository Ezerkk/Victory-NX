/* SPDX-License-Identifier: GPL-2.0-or-later
 * The gamepad (libScePad). What it answers follows src/runtime_pad.c of PS4 Core, by HayatoG; what is pressed comes from
 * host_pad, of who uses this folder. No vibration yet. */
#include "devices.h"

enum { BAD_ARGUMENT = (int32_t)0x80920001, BAD_HANDLE = (int32_t)0x80920003, ALREADY = (int32_t)0x80920004, NOT_READY = (int32_t)0x80920005 };
enum { HANDLE = 1, USER = 1 };
typedef struct {
    uint32_t buttons;
    uint8_t sticks[4], triggers[2], zeros[2];
    float orientation[4], acceleration[3], turning[3];
    uint8_t touches, more_zeros[3];
    uint32_t touch_time;
    struct { uint16_t x, y; uint8_t id, zeros[3]; } touch[2];
    uint8_t connected, connected_zeros[3];
    uint64_t time;
    uint8_t extension[16], connections, last_zeros[15];
} Data;
_Static_assert(sizeof(Data) == 120 && offsetof(Data, touch) == 60 && offsetof(Data, time) == 80, "ScePadData");
static bool ready, open;
static uint64_t reads;

static ABI int32_t pad_init(void) { ready = true; return 0; }
static ABI int32_t pad_open(int32_t user, int32_t type, int32_t index, const void *parameters) {
    (void)parameters;
    if (!ready) return NOT_READY;
    if (user != USER || (type != 0 && type != 2) || index) return BAD_ARGUMENT;
    if (__atomic_exchange_n(&open, true, __ATOMIC_ACQ_REL)) return ALREADY;
    return HANDLE;
}
static ABI int32_t pad_close(int32_t handle) {
    return handle == HANDLE && __atomic_exchange_n(&open, false, __ATOMIC_ACQ_REL) ? 0 : BAD_HANDLE;
}
static ABI int32_t pad_read(int32_t handle, Data *out) {
    if (handle != HANDLE || !open) return BAD_HANDLE;
    if (!out) return BAD_ARGUMENT;
    HostPad host = {0, {128, 128, 128, 128}};
    host_pad(&host);
    *out = (Data){.buttons = host.buttons, .connected = 1, .connections = 1, .time = now_ns() / 1000};
    memcpy(out->sticks, host.sticks, 4);
    out->triggers[0] = host.buttons & PAD_L2 ? 255 : 0;
    out->triggers[1] = host.buttons & PAD_R2 ? 255 : 0;
    out->orientation[3] = 1;
    out->acceleration[1] = 1; /* on a table: only gravity */
    if (host.buttons & PAD_TOUCH) {
        out->touches = 1;
        out->touch[0].x = 960;
        out->touch[0].y = 471;
    }
    ++reads;
    return 0;
}
static ABI int32_t pad_vibrate(int32_t handle, const uint8_t *strength) {
    return handle != HANDLE || !open ? BAD_HANDLE : strength ? 0 : BAD_ARGUMENT;
}

void pad_report(void) { if (ready) printf("controle: %s, lido %llu vezes\n", open ? "aberto" : "fechado", (unsigned long long)reads); }

const GuestExport guest_pad_exports[] = {
    GUEST_EXPORT("scePadInit", pad_init), GUEST_EXPORT("scePadOpen", pad_open), GUEST_EXPORT("scePadClose", pad_close),
    GUEST_EXPORT("scePadReadState", pad_read), GUEST_EXPORT("scePadSetVibration", pad_vibrate), {NULL, NULL}};
