/* SPDX-License-Identifier: GPL-2.0-or-later
 * libSceGnmDriver: the functions that write commands in the program's memory, and the ones that send them to the video
 * card (gpu.c). What each one writes, dword by dword, and its errors follow core/libraries/gnmdriver/gnmdriver.cpp and
 * gnmdriver_init.h of shadPS4. */
#include "devices.h"
#include "runtime.h"
#include <pthread.h>

enum { REFUSED = -1, BAD_ARGUMENT = (int32_t)0x80d11000, NOT_RETAIL = (int32_t)0x80d1500f, MOST_BYTES = 0x3ffffc };

/* ---- Writers ---- */
#define PACKET(code, body) (0xc0000000u | ((uint32_t)(body) - 1) << 16 | (uint32_t)(code) << 8)
enum { CODE_NOP = 0x10, CODE_WRITE = 0x37, CODE_WAIT = 0x3c, CODE_END = 0x47, CODE_ACQUIRE = 0x58, CODE_CONTEXT = 0x69, CODE_SHADER = 0x76 };
enum { INIT_SIZE = 0x100, TAIL = 11 };

static uint32_t *registers(uint32_t *to, uint32_t code, uint32_t first, uint32_t a, uint32_t b, int count) {
    *to++ = PACKET(code, count + 1);
    *to++ = first;
    *to++ = a;
    if (count == 2) *to++ = b;
    return to;
}
static uint32_t *shader1(uint32_t *to, uint32_t first, uint32_t a) { return registers(to, CODE_SHADER, first, a, 0, 1); }
static uint32_t *shader2(uint32_t *to, uint32_t first, uint32_t a, uint32_t b) { return registers(to, CODE_SHADER, first, a, b, 2); }
/* A register of the context: in a packet of its own, or, for the functions that only change a shader, in a NOP that
 * the card's firmware understands */
static uint32_t *context1(uint32_t *to, bool update, uint32_t first, uint32_t a) {
    return registers(to, update ? CODE_NOP : CODE_CONTEXT, update ? 0xc01e0000u | first : first, a, 0, 1);
}
static uint32_t *context2(uint32_t *to, bool update, uint32_t first, uint32_t a, uint32_t b) {
    return registers(to, update ? CODE_NOP : CODE_CONTEXT, update ? 0xc01e0000u | first : first, a, b, 2);
}
static void tail(uint32_t *to, uint32_t body) { /* the rest of the space of the function */
    to[0] = PACKET(CODE_NOP, body);
    to[1] = 0;
}

static ABI uint32_t draw_init(uint32_t *to, uint32_t size) { /* sceGnmDrawInitDefaultHardwareState200 */
    static const uint32_t sequence[] = {
        0xc0012800, 0x80000000, 0x80000000, 0xc0001200, 0, 0xc0055800, 0x2ec47fc0, 0xffffffff, 0, 0, 0, 10, /* clear the state */
        0xc0017600, 0x216, 0xffffffff, 0xc0017600, 0x217, 0xffffffff, 0xc0017600, 0x215, 0,
        0xc0016900, 0x2f9, 0x2d, 0xc0016900, 0x282, 8, 0xc0016900, 0x280, 0x80008, 0xc0016900, 0x281, 0xffff0000,
        0xc0016900, 0x204, 0, 0xc0016900, 0x206, 0x43f, 0xc0016900, 0x83, 0xffff, 0xc0016900, 0x317, 0x10,
        0xc0016900, 0x2fa, 0x3f800000, 0xc0016900, 0x2fc, 0x3f800000, 0xc0016900, 0x2fb, 0x3f800000, 0xc0016900, 0x2fd, 0x3f800000,
        0xc0016900, 0x202, 0xcc0010, 0xc0016900, 0x30e, 0xffffffff, 0xc0016900, 0x30f, 0xffffffff, 0xc0002f00, 1,
        0xc0017600, 7, 0x1701ff, 0xc0017600, 0x46, 0x1701fd, 0xc0017600, 0x87, 0x1701ff, 0xc0017600, 0xc7, 0x1701fd,
        0xc0017600, 0x107, 0x17, 0xc0017600, 0x147, 0x1701fd, 0xc0017600, 0x47, 0x1c,
        0xc0016900, 0x1b1, 2, 0xc0016900, 0x101, 0, 0xc0016900, 0x100, 0xffffffff, 0xc0016900, 0x103, 0, 0xc0016900, 0x284, 0,
        0xc0016900, 0x290, 0, 0xc0016900, 0x2ae, 0, 0xc0016900, 0x292, 0, 0xc0016900, 0x293, 0x6020000, 0xc0016900, 0x2f8, 0,
        0xc0016900, 0x2de, 0x1e9, 0xc0036900, 0x295, 0x100, 0x100, 4, 0xc0017900, 0x200, 0xe0000000};
    enum { SIZE = sizeof sequence / 4 };
    _Static_assert(SIZE == 12 + 0x76, "the sequence of shadPS4");
    if (size < INIT_SIZE) return 0;
    memcpy(to, sequence, sizeof sequence);
    tail(to + SIZE, INIT_SIZE - SIZE - 1);
    return INIT_SIZE;
}
static ABI uint32_t dispatch_init(uint32_t *to, uint32_t size) {
    static const uint32_t sequence[] = {0xc0017602, 0x216, 0xffffffff, 0xc0017602, 0x217, 0xffffffff, 0xc0017602, 0x215, 0x170,
                                        PACKET(CODE_ACQUIRE, 6), 0x28000000, 0, 0, 0, 0, 10};
    if (size < INIT_SIZE) return 0;
    memcpy(to, sequence, sizeof sequence);
    tail(to + 16, INIT_SIZE - 16 - 1);
    return INIT_SIZE;
}

/* A modifier changes some bits of the first resources register of a shader */
static bool bad_modifier(uint32_t modifier, uint32_t kept) { return modifier & kept; }
static uint32_t modified(uint32_t value, uint32_t modifier, uint32_t kept) { return modifier ? (value & kept) | modifier : value; }
enum { KEPT = 0xfcfffc3f };

static ABI int32_t set_cs(uint32_t *to, uint32_t size, const uint32_t *r) {
    if (!to || size <= 0x18 || !r || r[1]) return REFUSED;
    to = shader2(to, 0x20c, r[0], 0);
    to = shader2(to, 0x212, r[2], r[3]);
    *to++ = PACKET(CODE_SHADER, 4);
    *to++ = 0x207;
    for (int i = 4; i < 7; ++i) *to++ = r[i];
    tail(to, TAIL);
    return 0;
}
static ABI int32_t set_es(uint32_t *to, uint32_t size, const uint32_t *r, uint32_t modifier) {
    if (!to || size < 0x14 || !r || bad_modifier(modifier, KEPT) || r[1]) return REFUSED;
    to = shader2(to, 0xc8, r[0], 0);
    tail(shader2(to, 0xca, modified(r[2], modifier, KEPT), r[3]), TAIL);
    return 0;
}
static ABI int32_t set_ls(uint32_t *to, uint32_t size, const uint32_t *r, uint32_t modifier) {
    const uint32_t kept = modifier & 0xfffffc3f ? KEPT : 0xfffffc3f;
    if (!to || size < 0x17 || !r || bad_modifier(modifier, kept) || r[1]) return REFUSED;
    to = shader2(to, 0x148, r[0], 0);
    to = shader1(to, 0x14b, r[3]);
    tail(shader2(to, 0x14a, modified(r[2], modifier, kept), r[3]), TAIL);
    return 0;
}
static int32_t write_gs(uint32_t *to, uint32_t size, const uint32_t *r, bool update) {
    if (!to || size < 0x1d || !r || r[1]) return REFUSED;
    to = shader2(to, 0x88, r[0], 0);
    to = shader2(to, 0x8a, r[2], r[3]);
    to = context1(to, update, 0x2e5, r[4]);
    to = context1(to, update, 0x29b, r[5]);
    tail(context1(to, update, 0x2e4, r[6]), TAIL);
    return 0;
}
static int32_t write_hs(uint32_t *to, uint32_t size, const uint32_t *r, uint32_t config, bool update) {
    if (!to || size < (update ? 0x1d : 0x1e) || !r || r[1]) return REFUSED;
    to = shader2(to, 0x108, r[0], 0);
    to = shader2(to, 0x10a, r[2], r[3]);
    to = context2(to, update, 0x286, r[5], r[6]);
    to = context1(to, update, 0x2db, r[4]);
    tail(context1(to, update, 0x2d6, config), TAIL);
    return 0;
}
static int32_t write_vs(uint32_t *to, uint32_t size, const uint32_t *r, uint32_t modifier, bool update) {
    if (!to || size <= 0x1c || !r || bad_modifier(modifier, KEPT) || r[1]) return REFUSED;
    to = shader2(to, 0x48, r[0], 0);
    to = shader2(to, 0x4a, modified(r[2], modifier, KEPT), r[3]);
    to = context1(to, update, 0x207, r[6]);
    to = context1(to, update, 0x1b1, r[4]);
    tail(context1(to, update, 0x1c3, r[5]), TAIL);
    return 0;
}
static int32_t write_ps(uint32_t *to, uint32_t size, const uint32_t *r, bool update) {
    if (!to || size <= 0x27 || (r && r[1])) return REFUSED;
    to = shader2(to, 8, r ? r[0] : 0, 0);
    if (!r) { tail(context1(to, update, 0x203, 0), 0x20); return 0; } /* none */
    to = shader2(to, 10, r[2], r[3]);
    to = context2(to, update, 0x1c4, r[4], r[5]);
    to = context2(to, update, 0x1b3, r[6], r[7]);
    to = context1(to, update, 0x1b6, r[8]);
    to = context1(to, update, 0x1b8, r[9]);
    to = context1(to, update, 0x203, r[10]);
    tail(context1(to, update, 0x8f, r[11]), TAIL);
    return 0;
}
static ABI int32_t set_gs(uint32_t *to, uint32_t size, const uint32_t *r) { return write_gs(to, size, r, false); }
static ABI int32_t update_gs(uint32_t *to, uint32_t size, const uint32_t *r) { return write_gs(to, size, r, true); }
static ABI int32_t set_hs(uint32_t *to, uint32_t size, const uint32_t *r, uint32_t config) { return write_hs(to, size, r, config, false); }
static ABI int32_t update_hs(uint32_t *to, uint32_t size, const uint32_t *r, uint32_t config) { return write_hs(to, size, r, config, true); }
static ABI int32_t set_vs(uint32_t *to, uint32_t size, const uint32_t *r, uint32_t modifier) { return write_vs(to, size, r, modifier, false); }
static ABI int32_t update_vs(uint32_t *to, uint32_t size, const uint32_t *r, uint32_t modifier) { return write_vs(to, size, r, modifier, true); }
static ABI int32_t set_ps(uint32_t *to, uint32_t size, const uint32_t *r) { return write_ps(to, size, r, false); }
static ABI int32_t update_ps(uint32_t *to, uint32_t size, const uint32_t *r) { return write_ps(to, size, r, true); }

/* Marks: text for who looks at the commands */
static int32_t write_mark(uint32_t *to, uint32_t size, uint32_t kind, const char *text, const uint32_t *color) {
    if (!to || !text) return REFUSED;
    const size_t length = strlen(text), more = color ? 4 : 0;
    const size_t body = ((length + 8 + more) >> 2) + ((length + 12 + more) >> 3) * 2 + 1;
    if (body + 1 != size) return REFUSED;
    memset(to, 0, size * 4);
    to[0] = PACKET(CODE_NOP, body);
    to[1] = kind;
    memcpy(to + 2, text, length);
    if (color) memcpy((char *)(to + 2) + length + 9, color, 4);
    return 0;
}
static ABI int32_t push_mark(uint32_t *to, uint32_t size, const char *text) { return write_mark(to, size, 0x68750001, text, NULL); }
static ABI int32_t set_mark(uint32_t *to, uint32_t size, const char *text) { return write_mark(to, size, 0x68750003, text, NULL); }
static ABI int32_t push_color_mark(uint32_t *to, uint32_t size, const char *text, uint32_t color) {
    return write_mark(to, size, 0x6875000e, text, &color);
}
static ABI int32_t set_color_mark(uint32_t *to, uint32_t size) { /* shadPS4 leaves the space as it was */
    if (!to || size < 2) return REFUSED;
    tail(to, size - 1);
    return 0;
}
static ABI int32_t pop_mark(uint32_t *to, uint32_t size) {
    if (!to || size != 6) return REFUSED;
    memcpy(to, (const uint32_t[]){PACKET(CODE_NOP, 5), 0x68750002, 0, 0, 0, 0}, 24);
    return 0;
}
static ABI int32_t wait_flip(uint32_t *to, uint32_t size, int32_t screen, uint32_t buffer) {
    const uint64_t *labels = video_labels(screen);
    if (size != 7 || !labels || buffer >= SCREEN_BUFFERS) return REFUSED;
    const uint64_t label = (uintptr_t)&labels[buffer];
    memcpy(to, (const uint32_t[]){PACKET(CODE_WAIT, 6), 0x13, (uint32_t)label, (uint32_t)(label >> 32), 0, ~0u, 10}, 28);
    return 0;
}

/* ---- Sending ---- */
static pthread_mutex_t sending = PTHREAD_MUTEX_INITIALIZER; /* a frame and its flip go together */

typedef const uint32_t *const *Lists;
static bool good_lists(uint32_t count, Lists draws, const uint32_t *sizes, Lists constants, const uint32_t *constant_sizes) {
    if (!draws || !sizes || (constant_sizes && !constants)) return false;
    for (uint32_t i = 0; i < count; ++i)
        if (!sizes[i] || sizes[i] > MOST_BYTES || (constant_sizes && constant_sizes[i] > MOST_BYTES)) return false;
    return true;
}
static void send(uint32_t count, Lists draws, const uint32_t *sizes, Lists constants, const uint32_t *constant_sizes) {
    runtime_wait_begin("a placa de vídeo", NULL, "envio", NULL, 0);
    for (uint32_t i = 0; i < count; ++i)
        gpu_submit(draws[i], sizes[i] / 4, constants ? constants[i] : NULL, constant_sizes ? constant_sizes[i] / 4 : 0);
    runtime_wait_end();
}
static ABI int32_t submit(uint32_t count, Lists draws, const uint32_t *sizes, Lists constants, const uint32_t *constant_sizes) {
    if (!good_lists(count, draws, sizes, constants, constant_sizes)) return BAD_ARGUMENT;
    pthread_mutex_lock(&sending);
    send(count, draws, sizes, constants, constant_sizes);
    pthread_mutex_unlock(&sending);
    return 0;
}

/* The program leaves 64 dwords at the end of a frame, with what it wants to know when the card gets there. Here they
 * become the commands for that: the buffer is taken (its label is 1 until it leaves the screen), and then the flip. */
static void end_frame(uint32_t *end, uint64_t label) {
    enum { PLAIN = 0x68750777, LABEL = 0x68750778, INTERRUPT = 0x68750780, INTERRUPT_LABEL = 0x68750781 };
    uint32_t old[7];
    memcpy(old, end, sizeof old);
    memcpy(end, (const uint32_t[]){PACKET(CODE_WRITE, 4), 0x500, (uint32_t)label, (uint32_t)(label >> 32), 1}, 20);
    const bool interrupt = old[1] == INTERRUPT || old[1] == INTERRUPT_LABEL;
    const uint32_t rest = old[1] == LABEL ? 5 : interrupt ? 6 : 0;
    tail(end + 5, 64 - 5 - 1 - rest);
    end[6] = NOP_FLIP;
    uint32_t *const last = end + 64 - rest;
    const uint32_t event = (old[5] & 0x3f) + 0x500 + (old[6] & 0x3f) * 0x1000;
    if (old[1] == LABEL) memcpy(last, (const uint32_t[]){PACKET(CODE_WRITE, 4), 0x500, old[2] & ~3u, old[3], old[4]}, 20);
    if (old[1] == INTERRUPT) memcpy(last, (const uint32_t[]){PACKET(CODE_END, 5), event, 0, 0x1000000, 0, 0}, 24);
    if (old[1] == INTERRUPT_LABEL)
        memcpy(last, (const uint32_t[]){PACKET(CODE_END, 5), event, old[2] & ~3u, (old[3] & 0xffff) | 0x22000000, old[4], 0}, 24);
}
static ABI int32_t submit_and_flip(uint32_t count, Lists draws, const uint32_t *sizes, Lists constants, const uint32_t *constant_sizes,
                                   int32_t screen, uint32_t buffer) {
    /* The 8th argument is the mode of the flip and the 9th, which x64_call_native does not bring, is the number that
     * sceVideoOutGetFlipStatus gives back: both are in the program's stack */
    const int64_t argument = (int64_t)X64_M64(guest_context()->rsp + 8 + 2 * 8);
    const uint64_t *labels = video_labels(screen);
    if (!count || !good_lists(count, draws, sizes, constants, constant_sizes)) return BAD_ARGUMENT;
    if (!labels) return (int32_t)0x8029000b;
    uint32_t *const end = (uint32_t *)(uintptr_t)draws[count - 1] + sizes[count - 1] / 4 - 64;
    if (buffer >= SCREEN_BUFFERS || sizes[count - 1] < 256 || *end != PACKET(CODE_NOP, 63)) {
        printf("placa de vídeo: o fim do quadro não é o esperado (buffer %u, %#x)\n", buffer, sizes[count - 1] < 256 ? 0 : *end);
        return BAD_ARGUMENT;
    }
    pthread_mutex_lock(&sending);
    end_frame(end, (uintptr_t)&labels[buffer]);
    gpu_queue_flip(buffer, argument, draws[0]);
    send(count, draws, sizes, constants, constant_sizes);
    pthread_mutex_unlock(&sending);
    return 0;
}
static ABI int32_t submit_done(void) { gpu_frame_done(); return 0; }
static ABI int32_t submits_allowed(void) { return gpu_accepts(); }

/* ---- Queues of computing ---- */
static ABI int32_t map_queue(uint32_t pipe, uint32_t queue, const uint32_t *ring, uint32_t size, uint32_t *read_pointer) {
    if (pipe >= COMPUTE_PIPES) return (int32_t)0x80d17000;
    if (queue >= COMPUTE_QUEUES) return (int32_t)0x80d17001;
    if ((uintptr_t)ring % 256) return (int32_t)0x80d17003;
    if (!size || size & (size - 1)) return (int32_t)0x80d17002;
    if ((uintptr_t)read_pointer % 4) return (int32_t)0x80d17004;
    const uint32_t number = gpu_map_ring(pipe, ring, size, read_pointer);
    printf("placa de vídeo: fila de cálculo %u no canal %u, %u dwords\n", number, pipe, size);
    return number ? (int32_t)number : (int32_t)0x80d170ff;
}
static ABI int32_t unmap_queue(uint32_t number) { gpu_unmap_ring(number); return 0; }
static ABI void ring_bell(uint32_t number, uint32_t next) { if (number) gpu_ring_bell(number, next); }

/* ---- The rest ---- */
static ABI int32_t add_event(int64_t queue, uint64_t id, uint64_t user) {
    return events_add(queue, id, EVENT_GRAPHICS, user) ? 0 : (int32_t)0x80020009;
}
static ABI int32_t delete_event(int64_t queue, uint64_t id) { return events_remove(queue, id, EVENT_GRAPHICS) ? 0 : (int32_t)0x80020009; }
static ABI int32_t event_type(const Event *event) { return (int32_t)event->data; }
static ABI const void *tessellation_ring(void) { /* only the card uses what is there */
    static _Alignas(4096) uint8_t ring[128 << 10];
    return ring;
}
static ABI int32_t cores(int64_t unused, int32_t mask) { (void)unused; return mask; }
static ABI int32_t nothing(void) { return 0; }
static ABI int32_t not_retail(void) { return NOT_RETAIL; } /* only a PS4 of who makes games has it */
static ABI int32_t no_capture(void) { return (int32_t)0x80d15001; }
static ABI int32_t no_validation(void) { return (int32_t)0x80d13fff; }

/* Only the ones that the game imports */
const GuestExport guest_gnm_exports[] = {
    GUEST_EXPORT("sceGnmAddEqEvent", add_event), GUEST_EXPORT("sceGnmAreSubmitsAllowed", submits_allowed),
    GUEST_EXPORT("sceGnmDebugHardwareStatus", nothing), GUEST_EXPORT("sceGnmDeleteEqEvent", delete_event),
    GUEST_EXPORT("sceGnmDingDong", ring_bell), GUEST_EXPORT("sceGnmDisableMipStatsReport", nothing),
    GUEST_EXPORT("sceGnmDispatchInitDefaultHardwareState", dispatch_init), GUEST_EXPORT("sceGnmDrawInitDefaultHardwareState200", draw_init),
    GUEST_EXPORT("sceGnmDriverCaptureInProgress", nothing), GUEST_EXPORT("sceGnmDriverTriggerCapture", no_capture),
    GUEST_EXPORT("sceGnmFlushGarlic", nothing), GUEST_EXPORT("sceGnmGetEqEventType", event_type),
    GUEST_EXPORT("sceGnmGetEqTimeStamp", nothing), GUEST_EXPORT("sceGnmGetTheTessellationFactorRingBufferBaseAddress", tessellation_ring),
    GUEST_EXPORT("sceGnmInsertPopMarker", pop_mark), GUEST_EXPORT("sceGnmInsertPushColorMarker", push_color_mark),
    GUEST_EXPORT("sceGnmInsertPushMarker", push_mark), GUEST_EXPORT("sceGnmInsertSetColorMarker", set_color_mark),
    GUEST_EXPORT("sceGnmInsertSetMarker", set_mark), GUEST_EXPORT("sceGnmInsertWaitFlipDone", wait_flip),
    GUEST_EXPORT("sceGnmIsUserPaEnabled", nothing), GUEST_EXPORT("sceGnmLogicalCuIndexToPhysicalCuIndex", nothing),
    GUEST_EXPORT("sceGnmLogicalCuMaskToPhysicalCuMask", cores), GUEST_EXPORT("sceGnmMapComputeQueue", map_queue),
    GUEST_EXPORT("sceGnmMapComputeQueueWithPriority", map_queue), GUEST_EXPORT("sceGnmRequestFlipAndSubmitDone", nothing),
    GUEST_EXPORT("sceGnmRequestMipStatsReportAndReset", nothing), GUEST_EXPORT("sceGnmSetCsShader", set_cs),
    GUEST_EXPORT("sceGnmSetEsShader", set_es), GUEST_EXPORT("sceGnmSetGsRingSizes", nothing), GUEST_EXPORT("sceGnmSetGsShader", set_gs),
    GUEST_EXPORT("sceGnmSetHsShader", set_hs), GUEST_EXPORT("sceGnmSetLsShader", set_ls), GUEST_EXPORT("sceGnmSetPsShader", set_ps),
    GUEST_EXPORT("sceGnmSetVsShader", set_vs), GUEST_EXPORT("sceGnmSetupMipStatsReport", nothing),
    GUEST_EXPORT("sceGnmSubmitAndFlipCommandBuffers", submit_and_flip), GUEST_EXPORT("sceGnmSubmitCommandBuffers", submit),
    GUEST_EXPORT("sceGnmSubmitDone", submit_done), GUEST_EXPORT("sceGnmUnmapComputeQueue", unmap_queue),
    GUEST_EXPORT("sceGnmUpdateGsShader", update_gs), GUEST_EXPORT("sceGnmUpdateHsShader", update_hs),
    GUEST_EXPORT("sceGnmUpdatePsShader", update_ps), GUEST_EXPORT("sceGnmUpdateVsShader", update_vs),
    GUEST_EXPORT("sceGnmValidateCommandBuffers", no_validation), GUEST_EXPORT("sceRazorCaptureCommandBuffersOnlyImmediate", not_retail),
    GUEST_EXPORT("sceRazorCaptureCommandBuffersOnlySinceLastFlip", not_retail), GUEST_EXPORT("sceRazorCaptureImmediate", not_retail),
    GUEST_EXPORT("sceRazorCaptureSinceLastFlip", not_retail), GUEST_EXPORT("sceRazorIsLoaded", nothing), {NULL, NULL}};
