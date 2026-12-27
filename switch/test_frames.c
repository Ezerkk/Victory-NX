/* SPDX-License-Identifier: GPL-2.0-or-later
 * The frame generator (limitlessNX, external/limitlessnx) on the video card of the console: how long it takes, and how close the
 * frame that it makes is to the true one, with a picture of ours that moves (scene.h). It needs the file that
 * video/frames/build.sh --pack makes, in the folder of the program; without it there is nothing to test. */
#include "../boot/switch/speed.h"
#include "../tests/check.h"
#include "commands.h"
#include "scene.h"
#include <deko3d.h>
#include <limitless/fg.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>
#include <sys/stat.h>

void test_note(const char *format, ...) __attribute__((format(printf, 1, 2)));

#define FOLDER "sdmc:/switch/victory-nx"
enum { COMMANDS = 1 << 20, FRAMES = 4, TIMES = 12, SKIPPED = 4 };
static DkDevice device;
static DkQueue queue;
static DkCmdBuf commands;
static DkMemBlock command_memory, pixel_memory, clock_memory;
static uint64_t taken; /* bytes that the generator has */

static void complain(void *unused, const char *context, DkResult result, const char *message) {
    (void)unused;
    if (result != DkResult_Success) check_failed(context, 0, message, result, 0);
}
static DkMemBlock block(uint32_t size, uint32_t kind) {
    DkMemBlockMaker maker;
    dkMemBlockMakerDefaults(&maker, device, (size + DK_MEMBLOCK_ALIGNMENT - 1) & ~(DK_MEMBLOCK_ALIGNMENT - 1));
    maker.flags = kind;
    return dkMemBlockCreate(&maker);
}
static DkMemBlock take(const DkMemBlockMaker *maker) {
    taken += maker->size;
    return dkMemBlockCreate(maker);
}
static void run(void) {
    dkQueueSubmitCommands(queue, dkCmdBufFinishList(commands));
    dkQueueWaitIdle(queue);
    commands_clear(commands);
}
static void start(void) {
    DkDeviceMaker device_maker;
    dkDeviceMakerDefaults(&device_maker);
    device_maker.cbDebug = complain;
    device = dkDeviceCreate(&device_maker);
    const uint32_t shared = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
    command_memory = block(COMMANDS, shared);
    pixel_memory = block(1920 * 1080 * 4, DkMemBlockFlags_CpuCached | DkMemBlockFlags_GpuCached);
    clock_memory = block(DK_MEMBLOCK_ALIGNMENT, shared);
    DkCmdBufMaker command_maker;
    dkCmdBufMakerDefaults(&command_maker, device);
    commands = dkCmdBufCreate(&command_maker);
    dkCmdBufAddMemory(commands, command_memory, 0, COMMANDS);
    DkQueueMaker queue_maker;
    dkQueueMakerDefaults(&queue_maker, device);
    queue_maker.commandMemorySize = LIMITLESS_FG_QUEUE_COMMAND_MEMORY;
    queue = dkQueueCreate(&queue_maker);
}
static void stop(void) {
    dkQueueWaitIdle(queue);
    dkQueueDestroy(queue);
    commands_destroy(commands);
    dkMemBlockDestroy(clock_memory);
    dkMemBlockDestroy(pixel_memory);
    dkMemBlockDestroy(command_memory);
    dkDeviceDestroy(device);
}

static void put(const DkImage *to, const void *pixels, uint32_t width, uint32_t height, uint32_t bytes) {
    memcpy(dkMemBlockGetCpuAddr(pixel_memory), pixels, width * height * bytes);
    dkMemBlockFlushCpuCache(pixel_memory, 0, width * height * bytes);
    DkImageView view;
    dkImageViewDefaults(&view, to);
    dkCmdBufBarrier(commands, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_L2Cache);
    dkCmdBufCopyBufferToImage(commands, &(DkCopyBuf){dkMemBlockGetGpuAddr(pixel_memory), 0, 0}, &view, &(DkImageRect){0, 0, 0, width, height, 1}, 0);
    dkCmdBufBarrier(commands, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_L2Cache);
    run();
}
static void get(const DkImage *from, void *pixels, uint32_t width, uint32_t height) {
    DkImageView view;
    dkImageViewDefaults(&view, from);
    dkCmdBufBarrier(commands, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_L2Cache);
    dkCmdBufCopyImageToBuffer(commands, &view, &(DkImageRect){0, 0, 0, width, height, 1}, &(DkCopyBuf){dkMemBlockGetGpuAddr(pixel_memory), 0, 0}, 0);
    dkCmdBufBarrier(commands, DkBarrier_Full, DkInvalidateFlags_L2Cache);
    run();
    armDCacheFlush(dkMemBlockGetCpuAddr(pixel_memory), width * height * 4); /* what the processor may still have of before */
    memcpy(pixels, dkMemBlockGetCpuAddr(pixel_memory), width * height * 4);
}
static void clock_here(uint32_t which) { dkCmdBufReportCounter(commands, DkCounter_Timestamp, dkMemBlockGetGpuAddr(clock_memory) + 16 * which); }
static double between(uint32_t first, uint32_t last) { /* ms */
    const volatile uint64_t *const clocks = dkMemBlockGetCpuAddr(clock_memory);
    return (double)dkTimestampToNs(clocks[2 * last + 1] - clocks[2 * first + 1]) / 1e6;
}

static void keep(const char *name, const uint32_t *pixels, int width, int height) { /* a BMP: 24 bits, the last row first */
    enum { HEADER = 54 };
    const uint32_t row = (uint32_t)(width * 3 + 3) & ~3u, size = HEADER + row * (uint32_t)height;
    uint8_t *const file_bytes = calloc(1, size);
    if (!file_bytes) return;
    memcpy(file_bytes, "BM", 2);
    memcpy(file_bytes + 2, &size, 4);
    memcpy(file_bytes + 10, (const uint32_t[]){HEADER, 40, (uint32_t)width, (uint32_t)height, 1 | 24 << 16}, 20);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            const uint32_t color = pixels[(height - 1 - y) * width + x];
            memcpy(file_bytes + HEADER + row * (uint32_t)y + 3 * x, (const uint8_t[]){(uint8_t)(color >> 16), (uint8_t)(color >> 8), (uint8_t)color}, 3);
        }
    char path[96];
    snprintf(path, sizeof path, FOLDER "/quadros/%s.bmp", name);
    FILE *file = fopen(path, "wb");
    if (file) {
        fwrite(file_bytes, 1, size, file);
        fclose(file);
    }
    free(file_bytes);
}

typedef struct { double push, make, record; uint64_t bytes; double moving, fixed; int same; } Measure;
/* frames: FRAMES pictures and, after them, the true one between the two last */
static void measure(const void *pack, size_t pack_size, int width, int height, int quality, bool masked, uint32_t *const *frames, const uint8_t *mask, uint32_t *made, Measure *result) {
    const LimitlessFgConfig config = {.device = device, .width = (uint32_t)width, .height = (uint32_t)height, .quality = (uint32_t)quality,
                                      .memblock_create = take, .network_pack = pack, .network_pack_size = pack_size, .ui_mask = masked};
    taken = 0;
    LimitlessFg *const generator = limitless_fg_create(&config);
    CHECK(generator);
    result->bytes = taken;
    for (int still = 1; still >= 0; --still) { /* first nothing moves: the frame that is made has to be that one */
        limitless_fg_reset(generator);
        for (int i = 0; i < FRAMES; ++i) {
            put(limitless_fg_input(generator), frames[still ? 0 : i], (uint32_t)width, (uint32_t)height, 4);
            if (masked) put(limitless_fg_ui_input(generator), mask, limitless_fg_ui_width(generator), limitless_fg_ui_height(generator), 1);
            CHECK_EQ(limitless_fg_push_ui(generator, commands, masked), i > 0);
            run();
        }
        const DkImage *const image = limitless_fg_generate(generator, commands, 0.5f);
        CHECK(image);
        run();
        get(image, made, (uint32_t)width, (uint32_t)height);
        if (still) result->same = scene_worst(made, frames[0], width, height);
    }
    result->moving = scene_close(made, frames[FRAMES], width, height, 2);
    result->fixed = scene_close(made, frames[FRAMES], width, height, 1);
    result->push = result->make = result->record = 0;
    for (int i = 0; i < TIMES; ++i) { /* the two images that it has go on being the last ones */
        const u64 before = armGetSystemTick();
        clock_here(0);
        limitless_fg_push_ui(generator, commands, masked);
        clock_here(1);
        CHECK(limitless_fg_generate(generator, commands, 0.5f));
        clock_here(2);
        const double record = (double)armTicksToNs(armGetSystemTick() - before) / 1e6;
        run();
        if (i < SKIPPED) continue;
        result->record += record / (TIMES - SKIPPED);
        result->push += between(0, 1) / (TIMES - SKIPPED);
        result->make += between(1, 2) / (TIMES - SKIPPED);
    }
    limitless_fg_destroy(generator);
}

static double card_clock(void) { /* MHz */
    u32 hz = 0;
    ClkrstSession session;
    if (R_FAILED(clkrstInitialize())) return 0;
    if (R_SUCCEEDED(clkrstOpenSession(&session, PcvModuleId_GPU, 3))) {
        clkrstGetClockRate(&session, &hz);
        clkrstCloseSession(&session);
    }
    clkrstExit();
    return hz / 1e6;
}

int test_frames(void) {
    static const char path[] = FOLDER "/limitlessnx-network.pack";
    FILE *file = fopen(path, "rb");
    if (!file) {
        test_note("pulado: falta o limitlessnx-network.pack na pasta do programa");
        return 0;
    }
    fseek(file, 0, SEEK_END);
    const size_t pack_size = (size_t)ftell(file);
    rewind(file);
    void *const pack = memalign(256, (pack_size + 255) & ~255ull);
    CHECK(pack);
    CHECK_EQ(fread(pack, 1, pack_size, file), pack_size);
    fclose(file);
    const LimitlessFgPackStatus status = limitless_fg_check_pack(pack, pack_size);
    if (status != LimitlessFgPack_Ok) check_failed("limitlessnx-network.pack", 0, limitless_fg_pack_status_text(status), status, 0);

    mkdir(FOLDER "/quadros", 0777);
    speed_start(); /* as the game has it */
    svcSleepThread(300000000);
    start();
    static const int sizes[2][2] = {{1280, 720}, {1920, 1080}};
    static const char *const names[2][2] = {{"gerado-rapida", "gerado-rapida-mascara"}, {"gerado-qualidade", "gerado-qualidade-mascara"}};
    static Measure results[2][2][2]; /* size, network, mask */
    double before[2] = {0}, average = 0; /* how close the frame before is, for who does not generate, and the mix of the two */
    uint32_t *const drawing = malloc(SCENE_SIDE * SCENE_SIDE * 4);
    CHECK(drawing);
    scene_drawing(drawing);
    for (int s = 0; s < 2; ++s) {
        const int width = sizes[s][0], height = sizes[s][1];
        const size_t count = (size_t)(width * height);
        uint32_t *frames[FRAMES + 1], *const made = malloc(count * 4);
        uint8_t *const mask = malloc(count / 4);
        CHECK(made && mask);
        for (int i = 0; i <= FRAMES; ++i) {
            CHECK(frames[i] = malloc(count * 4));
            scene_draw(frames[i], drawing, width, height, i < FRAMES ? 2 * i : 2 * FRAMES - 3);
        }
        for (int y = 0; y < height / 2; ++y)
            for (int x = 0; x < width / 2; ++x) {
                uint32_t unused;
                bool any = false;
                for (int i = 0; i < 4; ++i) any |= scene_fixed(2 * x + (i & 1), 2 * y + (i >> 1), width, height, &unused);
                mask[y * (width / 2) + x] = any ? 255 : 0;
            }
        before[s] = scene_close(frames[FRAMES - 2], frames[FRAMES], width, height, 2);
        if (!s) {
            keep("anterior", frames[FRAMES - 2], width, height);
            keep("verdadeiro", frames[FRAMES], width, height);
            for (size_t i = 0; i < count; ++i) made[i] = (frames[FRAMES - 2][i] >> 1 & 0x7f7f7f7f) + (frames[FRAMES - 1][i] >> 1 & 0x7f7f7f7f);
            average = scene_close(made, frames[FRAMES], width, height, 2);
        }
        for (int quality = 0; quality < 2; ++quality)
            for (int masked = 0; masked < 2; ++masked) {
                measure(pack, pack_size, width, height, quality, masked, frames, mask, made, &results[s][quality][masked]);
                if (!s) keep(names[quality][masked], made, width, height);
            }
        for (int i = 0; i <= FRAMES; ++i) free(frames[i]);
        free(made);
        free(mask);
    }
    const double clock = card_clock();
    stop();
    speed_end();
    free(drawing);
    free(pack);

    char text[1300];
    size_t at = (size_t)snprintf(text, sizeof text, "placa a %.0f MHz; repetir o quadro %.1f dB, misturar os dois %.1f", clock, before[0], average);
    int far = 0, worse = 0;
    for (int s = 0; s < 2; ++s)
        for (int quality = 0; quality < 2; ++quality)
            for (int masked = 0; masked < 2; ++masked) {
                const Measure *const r = &results[s][quality][masked];
                far += r->same > 8; /* of 255: on a still picture the quality network is 5 away at its worst point, which no one sees */
                worse += r->moving < before[s] + 3;
                at += (size_t)snprintf(text + at, sizeof text - at, "; %d %s%s: %.2f + %.2f ms, processador %.2f, %llu MiB, movimento %.1f dB, fixo %.1f, parado %d", sizes[s][1], quality ? "qualidade" : "rápida",
                                       masked ? " com máscara" : "", r->push, r->make, r->record, (unsigned long long)(r->bytes >> 20), r->moving, r->fixed, r->same);
            }
    if (far || worse) check_failed("quadros", 0, text, far * 10 + worse, 0);
    test_note("%s", text);
    return 0;
}
