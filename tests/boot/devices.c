/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of the program of game.c: event queues, video card, screen, sound, gamepad and films, as a game uses them.
 * Gives 0, or 1000 and the line of the first thing that is not as on the PS4. */
#include "game.h"

#define CHECK(good) do { if (!(good)) return 1000 + __LINE__; } while (0)
#define ERROR(number) ((int)(0x80020000u | (number)))
#define PACKET(code, body) (0xc0000000u | ((uint32_t)(body) - 1) << 16 | (uint32_t)(code) << 8)
enum { NOP = 0x10, AUTO = 0x2d, WRITE = 0x37, WAIT = 0x3c, INNER = 0x3f, END = 0x47, RELEASE = 0x49, DMA = 0x50, CONTEXT = 0x69, SHADER = 0x76, USER = 0x79, CONSTANTS = 0x81,
       DUMP = 0x83, COUNT_CE = 0x84, COUNT_DE = 0x85, WAIT_CE = 0x86 };

static uint32_t *memory; /* of the program: commands, labels and buffers */
static uint64_t soon_enough(uint64_t start) { return sceKernelGetProcessTime() - start < 5000000; }

typedef struct { uint32_t *start, *at; } List;
static void add(List *list, uint32_t code, int count, const uint32_t *body) {
    *list->at++ = PACKET(code, count);
    for (int i = 0; i < count; ++i) *list->at++ = body[i];
}
#define ADD(list, code, ...) do { \
        static uint32_t body_[16]; \
        const uint32_t values_[] = {__VA_ARGS__}; \
        for (unsigned i_ = 0; i_ < sizeof values_ / 4; ++i_) body_[i_] = values_[i_]; \
        add(list, code, sizeof values_ / 4, body_); \
    } while (0)
#define LOW(place) ((uint32_t)(uintptr_t)(place))
#define HIGH(place) ((uint32_t)((uintptr_t)(place) >> 32))

static int queues(void) {
    Handle queue, other;
    Event event;
    int count = 9;
    uint32_t time = 20000, none = 0;
    CHECK(sceKernelCreateEqueue(0, "a") == ERROR(22) && sceKernelCreateEqueue(&queue, 0) == ERROR(22));
    CHECK(sceKernelCreateEqueue(&queue, "um nome com mais de trinta e duas letras") == ERROR(63));
    CHECK(!sceKernelCreateEqueue(&queue, "fila") && !sceKernelCreateEqueue(&other, "outra") && queue != other);
    const uint64_t before = sceKernelGetProcessTime();
    CHECK(sceKernelWaitEqueue(queue, &event, 1, &count, &time) == ERROR(60) && !count);
    CHECK(sceKernelGetProcessTime() - before >= 15000);
    CHECK(sceKernelWaitEqueue(queue, &event, 1, &count, &none) == ERROR(60));
    CHECK(sceKernelWaitEqueue(queue, 0, 1, &count, &none) == ERROR(14) && sceKernelWaitEqueue(queue, &event, 0, &count, &none) == ERROR(22));
    CHECK(!sceKernelDeleteEqueue(other) && sceKernelDeleteEqueue(other) == ERROR(9) && sceKernelWaitEqueue(other, &event, 1, &count, 0) == ERROR(9));
    CHECK(sceGnmAddEqEvent(other, 0x40, 0) == ERROR(9) && !sceKernelDeleteEqueue(queue));
    return 0;
}

/* A shader that only has what is around one: 16 dwords of code, one place for a texture, and the header */
static void write_shader(uint32_t *at) {
    const uint32_t header[] = {0x5362724f, 0x01726468, 64 << 8, 1 << 8 | 1, 0x11223344, 0x55667788, 0};
    for (int i = 0; i < 32; ++i) at[i] = 0xbf800000; /* S_NOP */
    at[0] = 0xbeeb03ff;
    at[1] = 9; /* the header is at (9 + 1) * 2 */
    at[15] = 0xbf810000; /* S_ENDPGM */
    at[18] = 1u << 25; /* kind 0, in the first registers of the program */
    for (int i = 0; i < 7; ++i) at[20 + i] = header[i];
}

static int gpu(void) {
    Handle queue;
    Event event;
    int count;
    uint32_t time = 5000000, size;
    volatile uint32_t *const label = memory + 0x1000;
    const uint32_t *commands[2], *constants[2];
    uint32_t sizes[2], constant_sizes[2];
    static uint32_t shader[16];
    List list = {memory, memory}, inner = {memory + 0x2000, memory + 0x2000}, ce = {memory + 0x3000, memory + 0x3000};
    for (int i = 0; i < 16; ++i) shader[i] = 0x100u + (uint32_t)i;
    uint32_t *const code = memory + 0x3c00;
    write_shader(code);
    shader[0] = LOW(code) >> 8 | HIGH(code) << 24;
    for (int i = 0; i < 64; ++i) label[i] = 7;
    CHECK(!sceKernelCreateEqueue(&queue, "placa") && !sceGnmAddEqEvent(queue, 0x40, (void *)0x55));

    /* What the functions write: the right number of dwords, and packets that follow each other */
    CHECK(sceGnmDrawInitDefaultHardwareState200(list.at, 255) == 0 && sceGnmDrawInitDefaultHardwareState200(list.at, 256) == 256);
    CHECK(list.at[0] == 0xc0012800 && list.at[12] == 0xc0017600 && list.at[130] == PACKET(NOP, 125));
    list.at += 256;
    CHECK(sceGnmDispatchInitDefaultHardwareState(list.at, 256) == 256);
    list.at += 256;
    CHECK(sceGnmSetVsShader(list.at, 29, shader, 0) == -1); /* the high part of the address has to be 0 */
    shader[1] = 0;
    CHECK(!sceGnmSetVsShader(list.at, 29, shader, 0) && list.at[2] == shader[0] && list.at[6] == 0x102);
    list.at += 29;
    CHECK(!sceGnmSetPsShader(list.at, 40, shader));
    list.at += 40;
    CHECK(!sceGnmSetPsShader(list.at, 40, 0));
    list.at += 40;
    CHECK(!sceGnmUpdatePsShader(list.at, 40, shader) && list.at[8] == PACKET(NOP, 3) && list.at[9] == 0xc01e01c4);
    list.at += 40;
    CHECK(!sceGnmSetCsShader(list.at, 25, shader));
    list.at += 25;
    size = 2 + (4 + 8) / 4 + (4 + 12) / 8 * 2;
    CHECK(sceGnmInsertPushMarker(list.at, size + 1, "sol!") == -1 && !sceGnmInsertPushMarker(list.at, size, "sol!"));
    list.at += size;
    CHECK(!sceGnmInsertPopMarker(list.at, 6));
    list.at += 6;

    ADD(&list, SHADER, 12, shader[0], 10 << 20, 63 | 31 << 14, 9u << 28 | 8 << 20, 0, 0, 0, 0); /* 64x32, RGBA8 */
    ADD(&list, CONTEXT, 0x318, shader[0], 1280 / 8 - 1, 1280 * 720 / 64 - 1, 0, 10 << 2, 14);
    ADD(&list, CONTEXT, 0x8e, 15, 15);
    ADD(&list, CONTEXT, 0x202, 1 << 4);
    ADD(&list, USER, 0x242, 4);
    ADD(&list, AUTO, 3, 2);
    ADD(&inner, WRITE, 0x500, LOW(label + 1), HIGH(label), 11, 12);
    ADD(&list, INNER, LOW(inner.start), HIGH(inner.start), (uint32_t)(inner.at - inner.start));
    ADD(&list, DMA, 2u << 29, 0xabcd, 0, LOW(label + 4), HIGH(label), 16);     /* 4 dwords with a value */
    ADD(&list, DMA, 0, LOW(label + 1), HIGH(label), LOW(label + 8), HIGH(label), 8); /* a copy */
    ADD(&ce, CONSTANTS, 64, 21, 22);
    ADD(&ce, DUMP, 64, 2, LOW(label + 12), HIGH(label));
    ADD(&ce, COUNT_CE, 0);
    ADD(&ce, CONSTANTS, 64, 23);
    ADD(&ce, DUMP, 64, 1, LOW(label + 14), HIGH(label));
    ADD(&list, WAIT_CE, 0);
    ADD(&list, DMA, 0, LOW(label + 12), HIGH(label), LOW(label + 16), HIGH(label), 8); /* what the constants left */
    ADD(&list, COUNT_DE, 0);
    ADD(&list, WAIT, 0x13, LOW(label + 20), HIGH(label), 5, 0xff, 10); /* until the program writes a 5 there */
    ADD(&list, END, 0x500, LOW(label + 22), HIGH(label) | 2u << 24 | 2u << 29, 31, 32);

    commands[0] = list.start;
    sizes[0] = (uint32_t)(list.at - list.start) * 4;
    constants[0] = ce.start;
    constant_sizes[0] = (uint32_t)(ce.at - ce.start) * 4;
    CHECK(sceGnmSubmitCommandBuffers(1, 0, sizes, 0, 0) == (int)0x80d11000);
    CHECK(sceGnmAreSubmitsAllowed() == 1 && !sceGnmSubmitCommandBuffers(1, commands, sizes, constants, constant_sizes));
    uint32_t little = 30000;
    CHECK(sceKernelWaitEqueue(queue, &event, 1, &count, &little) == ERROR(60) && label[22] == 7); /* it is still waiting */
    CHECK(!sceGnmSubmitDone() && !sceGnmAreSubmitsAllowed());
    __atomic_store_n(&label[20], 0xf05, __ATOMIC_RELEASE);
    CHECK(!sceKernelWaitEqueue(queue, &event, 1, &count, &time) && count == 1);
    CHECK(event.id == 0x40 && event.filter == -14 && event.user == 0x55 && sceGnmGetEqEventType(&event) == 0x40);
    CHECK(label[22] == 31 && label[23] == 32 && label[0] == 7 && label[1] == 11 && label[2] == 12 && label[3] == 7);
    CHECK(label[4] == 0xabcd && label[7] == 0xabcd && label[8] == 11 && label[9] == 12 && label[10] == 7);
    CHECK(label[12] == 21 && label[13] == 22 && label[16] == 21 && label[17] == 22);
    const uint64_t start = sceKernelGetProcessTime();
    while (label[14] != 23 && soon_enough(start)) sceKernelUsleep(100); /* the constants may go on after the draws */
    CHECK(label[14] == 23);
    while (!sceGnmAreSubmitsAllowed() && soon_enough(start)) sceKernelUsleep(100);
    CHECK(sceGnmAreSubmitsAllowed() == 1);

    /* A queue of computing: 64 dwords, and packets of 8, so it goes around twice */
    uint32_t *const ring = memory + 0x3400;
    volatile uint32_t *const read = label + 32;
    CHECK(sceGnmMapComputeQueue(7, 0, ring, 64, (void *)read) == (int)0x80d17000 && sceGnmMapComputeQueue(1, 0, ring, 48, (void *)read) == (int)0x80d17002);
    CHECK(!sceGnmAddEqEvent(queue, 1, 0));
    const int number = sceGnmMapComputeQueue(1, 3, ring, 64, (void *)read);
    CHECK(number > 0 && !*read);
    for (uint32_t i = 1; i <= 16; ++i) {
        List turn = {ring, ring + (i - 1) % 8 * 8};
        ADD(&turn, RELEASE, 0x500, 1u << 29 | 2u << 24, LOW(label + 34), HIGH(label), i, 0, 0);
        sceGnmDingDong((uint32_t)number, i % 8 * 8);
        CHECK(!sceKernelWaitEqueue(queue, &event, 1, &count, &time) && event.id == 1 && event.data == 1 && label[34] == i);
        while (*read != i % 8 * 8 && soon_enough(start)) sceKernelUsleep(100);
        CHECK(*read == i % 8 * 8);
    }
    CHECK(!sceGnmUnmapComputeQueue((uint32_t)number) && !sceGnmDeleteEqEvent(queue, 0x40) && !sceKernelDeleteEqueue(queue));
    return 0;
}

/* The commands of a frame that only waits for its buffer and writes `value` in label[40] */
static int one_frame(int handle, uint32_t number, uint32_t value) {
    volatile uint32_t *const label = memory + 0x1000;
    List list = {memory + number % 2 * 0x400, memory + number % 2 * 0x400};
    CHECK(!sceGnmInsertWaitFlipDone(list.at, 7, handle, number % 2));
    list.at += 7;
    ADD(&list, WRITE, 0x500, LOW(label + 40), HIGH(label), value);
    uint32_t *const last = list.at;
    for (int j = 0; j < 64; ++j) last[j] = 0;
    last[0] = PACKET(NOP, 63);
    last[1] = 0x68750777;
    const uint32_t *commands = list.start, size = (uint32_t)(last + 64 - list.start) * 4;
    CHECK(!sceGnmSubmitAndFlipCommandBuffers(1, &commands, &size, 0, 0, handle, number % 2, 1, number) && !sceGnmSubmitDone());
    return 0;
}
static int screen(void) {
    enum { FRAMES = 12, SLOW = 8 };
    static uint32_t attribute[10];
    static void *buffers[2];
    ScreenStatus status;
    const int handle = sceVideoOutOpen(1, 0, 0, 0);
    CHECK(handle > 0 && sceVideoOutOpen(1, 0, 0, 0) == (int)0x80290009 && sceVideoOutOpen(1, 0, 1, 0) == (int)0x80290001);
    sceVideoOutSetBufferAttribute(attribute, 0x80000000, 0, 0, 1920, 1080, 1920);
    CHECK(attribute[0] == 0x80000000 && attribute[3] == 1920 && attribute[4] == 1080 && attribute[5] == 1920 && !attribute[6]);
    buffers[0] = memory + 0x10000;
    buffers[1] = memory + 0x18000;
    CHECK(sceVideoOutRegisterBuffers(handle + 1, 0, buffers, 2, attribute) == (int)0x8029000b);
    CHECK(sceVideoOutRegisterBuffers(handle, 0, buffers, 2, attribute) == 0);
    CHECK(sceVideoOutRegisterBuffers(handle, 1, buffers, 1, attribute) == (int)0x80290010);
    CHECK(!sceVideoOutGetFlipStatus(handle, &status) && status.count == 0 && status.argument == -1 && status.buffer == -1);
    CHECK(!sceVideoOutSetFlipRate(handle, 1)); /* 30 frames per second */
    volatile uint32_t *const label = memory + 0x1000;
    const uint64_t start = sceKernelGetProcessTime();
    for (uint32_t i = 0; i < FRAMES; ++i) {
        List list = {memory + i % 2 * 0x400, memory + i % 2 * 0x400};
        CHECK(!sceGnmInsertWaitFlipDone(list.at, 7, handle, i % 2)); /* until that buffer leaves the screen */
        list.at += 7;
        ADD(&list, WRITE, 0x500, LOW(label + 40), HIGH(label), i + 1);
        uint32_t *const last = list.at;
        for (int j = 0; j < 64; ++j) last[j] = 0;
        last[0] = PACKET(NOP, 63);
        last[1] = i % 3 ? 0x68750777 : 0x68750778; /* in some of them, a value to write when the frame ends */
        last[2] = LOW(label + 41);
        last[3] = HIGH(label);
        last[4] = 100 + i;
        const uint32_t *commands = list.start, size = (uint32_t)(last + 64 - list.start) * 4;
        CHECK(!sceGnmSubmitAndFlipCommandBuffers(1, &commands, &size, 0, 0, handle, i % 2, 1, 1000 + i) && !sceGnmSubmitDone());
        /* as a game does: no more than one frame ahead of the screen */
        do { CHECK(!sceVideoOutGetFlipStatus(handle, &status) && soon_enough(start)); sceKernelUsleep(500); } while (status.count < i);
        CHECK(status.argument == (i ? (int64_t)(1000 + status.count - 1) : -1) || status.count == i + 1);
    }
    do { CHECK(!sceVideoOutGetFlipStatus(handle, &status) && soon_enough(start)); sceKernelUsleep(500); } while (status.count < FRAMES);
    CHECK(status.argument == 1000 + FRAMES - 1 && status.buffer == (FRAMES - 1) % 2 && !status.pending && !status.from_gpu);
    CHECK(label[40] == FRAMES && label[41] == 100 + (FRAMES - 1) / 3 * 3);
    CHECK(sceKernelGetProcessTime() - start >= (FRAMES - 1) * 33000); /* at the pace of the screen */

    /* A frame that comes late is shown at once, and the buffer that it replaces is free at once too. Most of the times:
     * this system may have something else to do. */
    int soon = 0, free_soon = 0;
    for (uint32_t i = 0; i < SLOW; ++i) {
        const uint32_t number = FRAMES + 2 * i;
        sceKernelUsleep(41000);
        const uint64_t before = sceKernelGetProcessTime();
        CHECK(!one_frame(handle, number, 1000 + number));
        do { CHECK(!sceVideoOutGetFlipStatus(handle, &status) && soon_enough(start)); sceKernelUsleep(300); } while (status.count <= number);
        soon += sceKernelGetProcessTime() - before < 8000;
        const uint64_t again = sceKernelGetProcessTime();
        CHECK(!one_frame(handle, number + 1, 1001 + number)); /* too early to be shown, but in a buffer that is free */
        while (label[40] != 1001 + number && soon_enough(start)) sceKernelUsleep(300);
        free_soon += sceKernelGetProcessTime() - again < 8000;
        do { CHECK(!sceVideoOutGetFlipStatus(handle, &status) && soon_enough(start)); sceKernelUsleep(300); } while (status.count <= number + 1);
        CHECK(sceKernelGetProcessTime() - before >= 16000); /* what the first one was late is not added to the pace */
    }
    CHECK(soon > SLOW / 2 && free_soon > SLOW / 2);
    return 0;
}

/* A frame that asks to be told when it ends. It only ends after `value` is in label[44]. */
static int asking_frame(int handle, uint32_t place, uint32_t buffer, uint32_t value) {
    volatile uint32_t *const label = memory + 0x1000;
    List list = {memory + place * 0x400, memory + place * 0x400};
    CHECK(!sceGnmInsertWaitFlipDone(list.at, 7, handle, buffer));
    list.at += 7;
    ADD(&list, WAIT, 0x13, LOW(label + 44), HIGH(label), value, ~0u, 10);
    ADD(&list, WRITE, 0x500, LOW(label + 45), HIGH(label), value);
    uint32_t *const last = list.at;
    for (int j = 0; j < 64; ++j) last[j] = 0;
    last[0] = PACKET(NOP, 63);
    last[1] = 0x68750781; /* an event, and a value to write */
    last[2] = LOW(label + 46);
    last[3] = HIGH(label);
    last[4] = value;
    last[5] = 0x28;
    last[6] = 5;
    const uint32_t *commands = list.start, size = (uint32_t)(last + 64 - list.start) * 4;
    CHECK(!sceGnmSubmitAndFlipCommandBuffers(1, &commands, &size, 0, 0, handle, buffer, 1, value) && !sceGnmSubmitDone());
    return 0;
}
/* A program that prepares each frame where the one before is not is told early that it ended, once, and may prepare the
 * next one meanwhile; the one that writes again where it was is not */
static int ahead(void) {
    enum { LEARNING = 80, AGAIN = 6 };
    Handle queue;
    Event event;
    int count;
    uint32_t time = 5000000, little = 40000, value = 1;
    volatile uint32_t *const label = memory + 0x1000;
    CHECK(!sceVideoOutSetFlipRate(1, 0) && !sceKernelCreateEqueue(&queue, "fim") && !sceGnmAddEqEvent(queue, 0x40, 0));
    label[44] = label[45] = label[46] = 0; /* and the buffer on the screen is the second one */
    for (; value <= LEARNING; ++value) {
        CHECK(!asking_frame(1, value % 2, (value + 1) % 2, value));
        label[44] = value;
        CHECK(!sceKernelWaitEqueue(queue, &event, 1, &count, &time) && count == 1 && event.id == 0x40 && label[46] == value);
    }
    for (int i = 0; i < AGAIN; ++i, ++value) {
        CHECK(!asking_frame(1, value % 2, (value + 1) % 2, value));
        CHECK(!sceKernelWaitEqueue(queue, &event, 1, &count, &time) && label[46] == value && label[45] == value - 1); /* it goes on */
        CHECK(!sceGnmAreSubmitsAllowed());
        label[44] = value;
        const uint64_t start = sceKernelGetProcessTime();
        while (!sceGnmAreSubmitsAllowed() && soon_enough(start)) sceKernelUsleep(100);
        CHECK(label[45] == value && sceKernelWaitEqueue(queue, &event, 1, &count, &little) == ERROR(60)); /* and only once */
    }
    for (int i = 0; i < AGAIN; ++i, ++value) { /* in the same place, which only shows when the second one comes */
        CHECK(!asking_frame(1, 0, (value + 1) % 2, value));
        if (i > 1) CHECK(sceKernelWaitEqueue(queue, &event, 1, &count, &little) == ERROR(60) && label[46] == value - 1);
        label[44] = value;
        CHECK(!sceKernelWaitEqueue(queue, &event, 1, &count, &time) && label[46] == value);
        const uint64_t start = sceKernelGetProcessTime();
        while (!sceGnmAreSubmitsAllowed() && soon_enough(start)) sceKernelUsleep(100);
        CHECK(label[45] == value);
    }
    CHECK(!sceKernelDeleteEqueue(queue) && !sceVideoOutSetFlipRate(1, 1));
    return 0;
}

static int sound_and_pad(void) {
    static int16_t silence[256 * 2];
    CHECK(!sceAudioOutInit() && sceAudioOutInit() == (int)0x8026000e);
    CHECK(sceAudioOutOpen(255, 0, 0, 100, 48000, 1) == (int)0x80260006 && sceAudioOutOpen(255, 0, 0, 256, 44100, 1) == (int)0x80260008);
    const int port = sceAudioOutOpen(255, 0, 0, 256, 48000, 1);
    CHECK(port > 0);
    const uint64_t start = sceKernelGetProcessTime();
    for (int i = 0; i < 20; ++i) CHECK(sceAudioOutOutput(port, silence) == 512);
    const uint64_t passed = sceKernelGetProcessTime() - start;
    CHECK(passed >= 18 * 5333 - 2000 && passed < 1000000);
    CHECK(!sceAudioOutClose(port) && sceAudioOutOutput(port, silence) == (int)0x80260001);

    /* Half a second of two notes, each in its port, which who has the console can hear */
    static float notes[2][256][8];
    static const float turn[2] = {1.99668366f, 1.99473646f}, first[2] = {.0575641f, .0725025f}; /* 440 and 554 Hz: 2 cos w, sin w */
    float last[2] = {0, 0}, now[2] = {first[0], first[1]};
    const int one = sceAudioOutOpen(255, 0, 0, 256, 48000, 5), other = sceAudioOutOpen(255, 0, 0, 256, 48000, 0x10005);
    CHECK(one > 0 && other > 0 && one != other);
    const uint64_t began = sceKernelGetProcessTime();
    for (int i = 0; i < 94; ++i) {
        for (int k = 0; k < 256; ++k)
            for (int n = 0; n < 2; ++n) {
                notes[n][k][n] = now[n] * .2f * (float)(94 * 256 - (i * 256 + k)) / (94 * 256); /* one in each side, and it fades */
                const float next = turn[n] * now[n] - last[n];
                last[n] = now[n];
                now[n] = next;
            }
        CHECK(sceAudioOutOutput(one, notes[0]) == 2048 && sceAudioOutOutput(other, notes[1]) == 2048);
    }
    CHECK(!sceAudioOutOutput(one, 0) && sceKernelGetProcessTime() - began >= 90 * 5333);
    sceKernelUsleep(100000); /* what was kept ahead */
    CHECK(!sceAudioOutClose(one) && !sceAudioOutClose(other));

    static uint8_t state[120];
    CHECK(!scePadInit() && scePadOpen(1, 0, 1, 0) == (int)0x80920001);
    const int pad = scePadOpen(1, 0, 0, 0);
    CHECK(pad > 0 && scePadOpen(1, 0, 0, 0) == (int)0x80920004 && !scePadReadState(pad, state) && state[76] == 1);
    CHECK(!scePadSetVibration(pad, silence) && !scePadClose(pad) && scePadReadState(pad, state) == (int)0x80920003);
    return 0;
}

static volatile int notices[4], freed;
static void notice(void *object, int number, int source, void *data) {
    (void)source; (void)data;
    if (object == memory && number < 4) __atomic_fetch_add(&notices[number], 1, __ATOMIC_SEQ_CST);
}
static int given; /* places for pictures, one after the other */
static uint32_t *place_of(int number) { return memory + 0x20000 + number * 0x100000; }
static void *allocate(void *object, uint32_t alignment, uint32_t size) {
    return object == memory && alignment <= 0x4000 && size <= 4 << 20 && given < 2 ? place_of(given++) : 0;
}
static void release(void *object, void *place) { freed += object == memory && (place == place_of(0) || (given > 1 && place == place_of(1))); }
static int written(const uint8_t *light) { /* the number of a picture of tests/film/make.py */
    int number = 0;
    for (int bar = 0; bar < 8; ++bar) number = number << 1 | (light[300 * 1920 + bar * 240 + 120] > 120);
    return number;
}
static int films(void) {
    static struct {
        void *object;
        void *(*allocate)(void *, uint32_t, uint32_t);
        void (*release)(void *, void *);
        void *(*allocate_texture)(void *, uint32_t, uint32_t);
        void (*release_texture)(void *, void *);
        void *files[5], *events;
        void (*notice)(void *, int, int, void *);
        uint64_t rest[3];
    } setup;
    static uint32_t stream[10], picture[26];
    CHECK(!sceAvPlayerInit(&setup));
    setup.object = setup.events = memory;
    setup.allocate = setup.allocate_texture = allocate;
    setup.release = setup.release_texture = release;
    setup.notice = notice;
    const Handle film = sceAvPlayerInit(&setup);
    CHECK(film && !sceAvPlayerIsActive(film) && sceAvPlayerStart(film) < 0 && !sceAvPlayerAddSource(film, "/app0/filme.mp4"));
    const uint64_t start = sceKernelGetProcessTime();
    while (!notices[2] && soon_enough(start)) sceKernelUsleep(1000);
    CHECK(notices[2] == 1 && sceAvPlayerStreamCount(film) == 1 && !sceAvPlayerGetStreamInfo(film, 0, stream) && stream[0] == 0 && stream[2] == 1920);
    CHECK(!sceAvPlayerEnableStream(film, 0) && sceAvPlayerIsActive(film) == 1 && !sceAvPlayerStart(film) && notices[3] == 1);
    /* Where there is no one to decode it, it is half a second of black */
    const bool black = *(uint64_t *)&stream[6] == 500;
    CHECK(black || (*(uint64_t *)&stream[6] == 3000 && stream[3] == 1088));
    int pictures = 0, last = -1;
    void *before = 0;
    while (sceAvPlayerIsActive(film) && soon_enough(start)) {
        if (sceAvPlayerGetVideoDataEx(film, picture)) {
            const uint8_t *const place = *(const uint8_t *const *)picture;
            ++pictures;
            CHECK((place == (void *)place_of(0) || place == (void *)place_of(1)) && picture[6] == 1920 && picture[7] == 1088);
            if (black) CHECK(*place == 16);
            else {
                const int number = written(place);
                CHECK(number > last && number < 90 && place != before); /* the last one may still be on its way to the screen */
                CHECK((int)*(uint64_t *)&picture[4] == number * 1000 / 30);
                last = number;
                before = (void *)place;
            }
        }
        sceKernelUsleep(2000);
    }
    CHECK(black ? pictures >= 5 && pictures <= 16 : pictures >= 60 && last == 89);
    while (!notices[1] && soon_enough(start)) sceKernelUsleep(1000);
    CHECK(notices[1] == 1 && !sceAvPlayerStop(film) && !sceAvPlayerClose(film) && freed == given && given == (black ? 1 : 2));
    return 0;
}

static int unfinished(void) { /* the program ends while the video card waits for what never comes */
    static List list;
    list.start = list.at = memory + 0x3800;
    memory[0x1030] = 0;
    ADD(&list, WAIT, 0x13, LOW(memory + 0x1030), HIGH(memory), 1, ~0u, 10);
    const uint32_t *commands = list.start, size = (uint32_t)(list.at - list.start) * 4;
    for (int i = 0; i < 3; ++i) CHECK(!sceGnmSubmitCommandBuffers(1, &commands, &size, 0, 0));
    return 0;
}

void bad_command(void) { /* the video card is told to write where there is nothing */
    static uint32_t list[5] = {PACKET(WRITE, 4), 0x500, 0x1230, 0, 1};
    const uint32_t *commands = list, size = sizeof list;
    sceGnmSubmitCommandBuffers(1, &commands, &size, 0, 0);
    for (;;) sceKernelUsleep(100000);
}

int devices(void) {
    void *place = 0;
    if (sceKernelMapFlexibleMemory(&place, 12 << 20, 0x33, 0)) return 1000;
    memory = place;
    /* The video card of the PS4 has addresses of 40 bits, and programs cut the rest */
    if (HIGH(memory) >> 8 || HIGH(&memory) >> 8) return 1000 + __LINE__;
    static int (*const parts[])(void) = {queues, gpu, screen, ahead, sound_and_pad, films, unfinished};
    for (unsigned i = 0; i < sizeof parts / sizeof *parts; ++i) {
        const int line = parts[i]();
        if (line) return line;
    }
    return 0;
}
