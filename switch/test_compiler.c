/* SPDX-License-Identifier: GPL-2.0-or-later
 * The optimizations of Ounce2NX in the shader compiler (shaders/uam/ounce2nx.patch), on the video card: the scenes of
 * tests/uam are drawn with and without them, many times. Each one must be, in every point and always, what the same
 * instructions give when each waits for all before it: the waits are what the PC cannot run. Between the two there may be
 * last digits, as a product and a sum may be one instruction, which rounds once. And how long the card takes. */
#include "../shaders/shaders.h"
#include "../tests/check.h"
#include "../tests/uam/random.h"
#include <deko3d.h>
#include <malloc.h>
#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

void test_note(const char *format, ...) __attribute__((format(printf, 1, 2)));

static const char people[] = {
#embed "../tests/uam/vs-people.glsl"
    , 0};
static const char lights[] = {
#embed "../tests/uam/ps-lights.glsl"
    , 0};
static const char conditions[] = {
#embed "../tests/uam/ps-tests.glsl"
    , 0};
enum { WIDE = 1280, HIGH = 720, POINTS = WIDE * HIGH, ACROSS = 96, DOWN = 54, LAYERS = 6, TEXELS = 64 };
enum { LARGE = 2, SCENES = LARGE + 24, WAYS = 4, SLOW = 2, FRAMES = 20, FEW = 2, TEXT = 32 << 10 }; /* scenes: the two above, and ones by chance; the first ways are the slow ones, of the two that follow */
static const char *const marks[WAYS] = {SHADER_PLAIN SHADER_SLOW, SHADER_SLOW, SHADER_PLAIN, ""};
static const char *const names[WAYS] = {"", "", "sem otimizações", "novo"};
enum { BONES = 0, NUMBERS = 0x1000, IMAGE_AT = 0x2000, SAMPLER_AT = 0x2100, CLOCKS = 0x2200, PICTURE = 0x3000, CORNERS = 0x8000,
       INDICES = CORNERS + 36 * (ACROSS + 1) * (DOWN + 1), DATA = INDICES + 12 * ACROSS * DOWN, CODE = 2 << 20 };
typedef struct { float place[4]; uint8_t bone[4]; float weight[4]; } Corner;
_Static_assert(sizeof(Corner) == 36, "corners");

/* ---- The compiler, with a stack for it ---- */
static void *modules[SCENES + 1][WAYS]; /* the last one: the corners */
static size_t sizes[SCENES + 1][WAYS];
static double compiling[WAYS];
static char errors[256];
static void *compile(void *unused) {
    (void)unused;
    char *text = malloc(TEXT);
    for (int scene = 0; text && scene <= SCENES && !*errors; ++scene)
        for (int way = 0; way < WAYS; ++way) {
            if (scene < LARGE || scene == SCENES) snprintf(text, TEXT, "%s\n", scene == SCENES ? people : scene ? conditions : lights);
            else random_shader((uint32_t)(scene - LARGE + 1), text, TEXT - 64);
            strcat(text, marks[way]);
            const u64 start = armGetSystemTick();
            modules[scene][way] = shader_compile(text, scene == SCENES ? SHADER_VERTEX : SHADER_PIXEL, &sizes[scene][way], errors, sizeof errors);
            compiling[way] += (double)armTicksToNs(armGetSystemTick() - start) / 1e6;
            if (!modules[scene][way]) { if (!*errors) snprintf(errors, sizeof errors, "sem mensagem"); break; }
            *errors = 0;
        }
    free(text);
    return NULL;
}

/* ---- The video card ---- */
static DkDevice device;
static DkQueue queue;
static DkCmdBuf commands;
static DkMemBlock code, data, command_memory, image_memory, seen_memory;
static DkImage target, texture;
static uint8_t *bytes;
static DkGpuAddr address;
static void complain(void *unused, const char *context, DkResult result, const char *message) {
    (void)unused;
    if (result != DkResult_Success) check_failed(context, 0, message, result, 0);
}
static DkMemBlock block(uint32_t size, uint32_t kind) {
    DkMemBlockMaker maker;
    dkMemBlockMakerDefaults(&maker, device, (size + DK_MEMBLOCK_ALIGNMENT - 1) & ~(DK_MEMBLOCK_ALIGNMENT - 1));
    maker.flags = kind;
    const DkMemBlock made = dkMemBlockCreate(&maker);
    if (!made) check_failed("compilador", 0, "memória da placa", size, 0);
    return made;
}
static void images(void) {
    DkImageLayout layouts[2];
    uint32_t at[2], size = 0;
    for (int i = 0; i < 2; ++i) {
        DkImageLayoutMaker maker;
        dkImageLayoutMakerDefaults(&maker, device);
        maker.flags = i ? 0 : DkImageFlags_UsageRender | DkImageFlags_HwCompression;
        maker.format = DkImageFormat_RGBA8_Unorm;
        maker.dimensions[0] = i ? TEXELS : WIDE, maker.dimensions[1] = i ? TEXELS : HIGH;
        dkImageLayoutInitialize(&layouts[i], &maker);
        const uint32_t alignment = dkImageLayoutGetAlignment(&layouts[i]);
        at[i] = (size + alignment - 1) & ~(alignment - 1);
        size = at[i] + (uint32_t)dkImageLayoutGetSize(&layouts[i]);
    }
    image_memory = block(size, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image);
    dkImageInitialize(&target, &layouts[0], image_memory, at[0]);
    dkImageInitialize(&texture, &layouts[1], image_memory, at[1]);
}
static void run(void) {
    dkQueueSubmitCommands(queue, dkCmdBufFinishList(commands));
    dkQueueWaitIdle(queue);
    dkCmdBufClear(commands);
}
static void fill(void) { /* what the scenes read */
    float (*bones)[4] = (float (*)[4])(bytes + BONES), (*numbers)[4] = (float (*)[4])(bytes + NUMBERS);
    for (int i = 0; i < 64; ++i) {
        const float angle = 0.12f * sinf((float)i * 1.7f), s = sinf(angle), c = cosf(angle);
        memcpy(bones[3 * i], (const float[4]){c, -s, 0, 0.04f * sinf((float)i)}, 16);
        memcpy(bones[3 * i + 1], (const float[4]){s, c, 0, 0.04f * cosf((float)i * 2)}, 16);
        memcpy(bones[3 * i + 2], (const float[4]){0, 0, 1, 0.1f * sinf((float)i * 0.5f)}, 16);
        for (int k = 0; k < 4; ++k) numbers[i][k] = 0.15f + 0.8f * (float)((i * 37 + k * 91 + 13) % 101) / 101;
    }
    Corner corner;
    for (int y = 0; y <= DOWN; ++y)
        for (int x = 0; x <= ACROSS; ++x) {
            const int i = y * (ACROSS + 1) + x;
            const float a = (float)(i * 7 % 11) / 11, b = 1 - a;
            corner = (Corner){{(float)x * 2.2f / ACROSS - 1.1f, (float)y * 2.2f / DOWN - 1.1f, (float)i, 1},
                              {(uint8_t)(x * 8 / (ACROSS + 1)), (uint8_t)(8 + y * 8 / (DOWN + 1)), (uint8_t)(x * 31 / ACROSS + 16), (uint8_t)(y * 15 / DOWN + 48)},
                              {a * 0.6f, b * 0.6f, a * 0.4f, b * 0.4f}};
            memcpy(bytes + CORNERS + sizeof corner * (size_t)i, &corner, sizeof corner);
        }
    uint16_t *index = (uint16_t *)(bytes + INDICES);
    for (int y = 0; y < DOWN; ++y)
        for (int x = 0; x < ACROSS; ++x) {
            const uint16_t at = (uint16_t)(y * (ACROSS + 1) + x), below = (uint16_t)(at + ACROSS + 1);
            const uint16_t six[6] = {at, (uint16_t)(at + 1), below, below, (uint16_t)(at + 1), (uint16_t)(below + 1)};
            memcpy(index, six, sizeof six), index += 6;
        }
    for (int i = 0; i < TEXELS * TEXELS; ++i) {
        const int x = i % TEXELS, y = i / TEXELS;
        const uint8_t color[4] = {(uint8_t)(x * 4), (uint8_t)(y * 4), (uint8_t)((x ^ y) * 4), (uint8_t)(128 + (x * y) % 128)};
        memcpy(bytes + PICTURE + 4 * i, color, 4);
    }
}
static void start(void) {
    const uint32_t shared = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
    DkDeviceMaker device_maker;
    dkDeviceMakerDefaults(&device_maker);
    device_maker.cbDebug = complain;
    device = dkDeviceCreate(&device_maker);
    code = block(CODE, shared | DkMemBlockFlags_Code);
    data = block(DATA, shared);
    command_memory = block(1 << 16, shared);
    seen_memory = block(POINTS * 4, DkMemBlockFlags_CpuCached | DkMemBlockFlags_GpuCached);
    dkMemBlockFlushCpuCache(seen_memory, 0, POINTS * 4); /* deko3d clears it with the CPU: what stays in its cache would go over the first image */
    images();
    bytes = dkMemBlockGetCpuAddr(data);
    address = dkMemBlockGetGpuAddr(data);
    fill();
    DkCmdBufMaker command_maker;
    dkCmdBufMakerDefaults(&command_maker, device);
    commands = dkCmdBufCreate(&command_maker);
    dkCmdBufAddMemory(commands, command_memory, 0, 1 << 16);
    DkQueueMaker queue_maker;
    dkQueueMakerDefaults(&queue_maker, device);
    queue = dkQueueCreate(&queue_maker);
    DkImageView picture;
    dkImageViewDefaults(&picture, &texture);
    dkImageDescriptorInitialize((DkImageDescriptor *)(bytes + IMAGE_AT), &picture, false, false);
    DkSampler sampler;
    dkSamplerDefaults(&sampler);
    sampler.minFilter = sampler.magFilter = DkFilter_Linear;
    sampler.wrapMode[0] = sampler.wrapMode[1] = DkWrapMode_Repeat;
    dkSamplerDescriptorInitialize((DkSamplerDescriptor *)(bytes + SAMPLER_AT), &sampler);
    dkCmdBufCopyBufferToImage(commands, &(DkCopyBuf){address + PICTURE, 0, 0}, &picture, &(DkImageRect){0, 0, 0, TEXELS, TEXELS, 1}, 0);
    run();
}
static void stop(void) {
    dkQueueWaitIdle(queue);
    dkQueueDestroy(queue);
    dkCmdBufDestroy(commands);
    dkMemBlockDestroy(seen_memory);
    dkMemBlockDestroy(image_memory);
    dkMemBlockDestroy(command_memory);
    dkMemBlockDestroy(data);
    dkMemBlockDestroy(code);
    dkDeviceDestroy(device);
}
static double draw(const DkShader *vertex, const DkShader *pixel) { /* milliseconds of the card */
    DkImageView view;
    dkImageViewDefaults(&view, &target);
    dkCmdBufBarrier(commands, DkBarrier_Full, DkInvalidateFlags_Shader | DkInvalidateFlags_L2Cache | DkInvalidateFlags_Descriptors | DkInvalidateFlags_Image);
    dkCmdBufBindRenderTarget(commands, &view, NULL);
    dkCmdBufSetViewports(commands, 0, &(DkViewport){0, 0, WIDE, HIGH, 0, 1}, 1);
    dkCmdBufSetScissors(commands, 0, &(DkScissor){0, 0, WIDE, HIGH}, 1);
    dkCmdBufClearColorFloat(commands, 0, DkColorMask_RGBA, 0.1f, 0.1f, 0.3f, 1);
    DkRasterizerState rasterizer;
    DkColorState color;
    DkColorWriteState color_write;
    DkBlendState blend;
    DkDepthStencilState depth;
    dkRasterizerStateDefaults(&rasterizer);
    rasterizer.cullMode = DkFace_None;
    dkColorStateDefaults(&color);
    dkColorStateSetBlendEnable(&color, 0, true); /* what is wrong in a layer is also seen under the others */
    dkColorWriteStateDefaults(&color_write);
    dkBlendStateDefaults(&blend);
    dkDepthStencilStateDefaults(&depth);
    depth.depthTestEnable = depth.depthWriteEnable = false;
    dkCmdBufBindRasterizerState(commands, &rasterizer);
    dkCmdBufBindColorState(commands, &color);
    dkCmdBufBindColorWriteState(commands, &color_write);
    dkCmdBufBindBlendState(commands, 0, &blend);
    dkCmdBufBindDepthStencilState(commands, &depth);
    DkShader const *const pair[] = {vertex, pixel};
    dkCmdBufBindShaders(commands, DkStageFlag_GraphicsMask, pair, 2);
    dkCmdBufBindUniformBuffer(commands, DkStage_Vertex, 0, address + BONES, 64 * 48);
    dkCmdBufBindUniformBuffer(commands, DkStage_Fragment, 0, address + NUMBERS, 64 * 16);
    const DkVtxAttribState attributes[] = {
        {.bufferId = 0, .offset = offsetof(Corner, place), .size = DkVtxAttribSize_4x32, .type = DkVtxAttribType_Float},
        {.bufferId = 0, .offset = offsetof(Corner, bone), .size = DkVtxAttribSize_4x8, .type = DkVtxAttribType_Uint},
        {.bufferId = 0, .offset = offsetof(Corner, weight), .size = DkVtxAttribSize_4x32, .type = DkVtxAttribType_Float}};
    dkCmdBufBindVtxAttribState(commands, attributes, 3);
    dkCmdBufBindVtxBufferState(commands, &(DkVtxBufferState){sizeof(Corner), 0}, 1);
    dkCmdBufBindVtxBuffer(commands, 0, address + CORNERS, INDICES - CORNERS);
    dkCmdBufBindIdxBuffer(commands, DkIdxFormat_Uint16, address + INDICES);
    dkCmdBufBindImageDescriptorSet(commands, address + IMAGE_AT, 1);
    dkCmdBufBindSamplerDescriptorSet(commands, address + SAMPLER_AT, 1);
    dkCmdBufBindTexture(commands, DkStage_Fragment, 0, dkMakeTextureHandle(0, 0));
    dkCmdBufBarrier(commands, DkBarrier_Full, 0);
    dkCmdBufReportCounter(commands, DkCounter_Timestamp, address + CLOCKS);
    dkCmdBufDrawIndexed(commands, DkPrimitive_Triangles, 6 * ACROSS * DOWN, LAYERS, 0, 0, 0);
    dkCmdBufBarrier(commands, DkBarrier_Full, 0);
    dkCmdBufReportCounter(commands, DkCounter_Timestamp, address + CLOCKS + 16);
    dkCmdBufBarrier(commands, DkBarrier_Full, DkInvalidateFlags_Image);
    dkCmdBufCopyImageToBuffer(commands, &view, &(DkImageRect){0, 0, 0, WIDE, HIGH, 1}, &(DkCopyBuf){dkMemBlockGetGpuAddr(seen_memory), 0, 0}, 0);
    run();
    dkMemBlockFlushCpuCache(seen_memory, 0, POINTS * 4);
    uint64_t clocks[4];
    memcpy(clocks, bytes + CLOCKS, sizeof clocks);
    return (double)dkTimestampToNs(clocks[3] - clocks[1]) / 1e6;
}

static int distance(const uint8_t *a, const uint8_t *b) { /* of two points, in the color that is farther */
    int far = 0;
    for (int k = 0; k < 4; ++k) far = abs(a[k] - b[k]) > far ? abs(a[k] - b[k]) : far;
    return far;
}

int test_compiler(void) {
    pthread_attr_t attributes;
    pthread_t thread;
    pthread_attr_init(&attributes);
    pthread_attr_setstacksize(&attributes, 2 << 20);
    CHECK_EQ(pthread_create(&thread, &attributes, compile, NULL), 0);
    pthread_join(thread, NULL);
    pthread_attr_destroy(&attributes);
    if (*errors) check_failed("compilador", 0, errors, 0, 1);
    for (int scene = 0; scene < LARGE; ++scene) /* the marks do something; by the sizes, that go up in steps, it may not be seen */
        for (int way = 1; way < WAYS; ++way)
            CHECK(sizes[scene][way] != sizes[scene][way - 1] || memcmp(modules[scene][way], modules[scene][way - 1], sizes[scene][way]));
    CHECK(sizes[0][1] == sizes[0][3] && memcmp(modules[0][1], modules[0][3], sizes[0][3]));

    start();
    static DkShader shaders[SCENES + 1][WAYS];
    uint32_t at = 0;
    for (int scene = 0; scene <= SCENES; ++scene)
        for (int way = 0; way < WAYS; ++way) {
            CHECK(at + sizes[scene][way] <= CODE);
            memcpy((uint8_t *)dkMemBlockGetCpuAddr(code) + at, modules[scene][way], sizes[scene][way]);
            DkShaderMaker maker;
            dkShaderMakerDefaults(&maker, code, at);
            dkShaderInitialize(&shaders[scene][way], &maker);
            at += ((uint32_t)sizes[scene][way] + DK_SHADER_CODE_ALIGNMENT - 1) & ~(DK_SHADER_CODE_ALIGNMENT - 1);
            free(modules[scene][way]), modules[scene][way] = NULL;
        }
    const uint8_t *const seen = dkMemBlockGetCpuAddr(seen_memory);
    uint8_t *const wanted[SLOW] = {malloc(POINTS * 4), malloc(POINTS * 4)}; /* what each one must be */
    CHECK(wanted[0] && wanted[1]);
    static double took[3][WAYS]; /* the two scenes, and a mean of the ones by chance */
    static uint64_t wrong[WAYS];
    static int apart, most_apart; /* points where the two are more than a last digit apart */
    static int frames[WAYS], most[WAYS], where[WAYS], drawn, plain_scenes, unsure; /* unsure: the same thing, twice, and not the same image */
    for (int scene = 0; scene < SCENES; ++scene) {
        const int count = scene < LARGE ? FRAMES : FEW, kind = scene < LARGE ? scene : LARGE;
        for (int way = 0; way < SLOW; ++way) {
            draw(&shaders[SCENES][way], &shaders[scene][way]);
            memcpy(wanted[way], seen, POINTS * 4);
            draw(&shaders[SCENES][way], &shaders[scene][way]);
            unsure += memcmp(wanted[way], seen, POINTS * 4) != 0;
        }
        for (int i = 0; i < POINTS; ++i) {
            const int far = distance(wanted[0] + 4 * i, wanted[1] + 4 * i);
            apart += far > 2;
            if (far > most_apart) most_apart = far;
        }
        int colors = 0; /* a scene of a single color would say nothing */
        for (int i = 1; i < POINTS; ++i) colors += memcmp(wanted[1] + 4 * i, wanted[1], 4) != 0;
        plain_scenes += colors < POINTS / 4;
        for (int frame = 0; frame < count; ++frame)
            for (int way = SLOW; way < WAYS; ++way) {
                took[kind][way] += draw(&shaders[SCENES][way], &shaders[scene][way]) / count / (kind == LARGE ? SCENES - LARGE : 1);
                ++drawn;
                if (!memcmp(seen, wanted[way - SLOW], POINTS * 4)) continue;
                if (!frames[way]++) where[way] = scene;
                for (int i = 0; i < POINTS; ++i) {
                    const int far = distance(seen + 4 * i, wanted[way - SLOW] + 4 * i);
                    wrong[way] += far > 0;
                    if (far > most[way]) most[way] = far;
                }
            }
    }
    free(wanted[0]), free(wanted[1]);
    stop();
    char times[400], bad[500] = "";
    snprintf(times, sizeof times, "luzes %.2f %.2f ms, testes %.2f %.2f ms, sorteadas %.2f %.2f ms; entre os dois, até %d de 255 e %d pontos longe",
             took[0][SLOW], took[0][SLOW + 1], took[1][SLOW], took[1][SLOW + 1], took[2][SLOW], took[2][SLOW + 1], most_apart, apart);
    for (int way = 0; way < WAYS; ++way)
        if (frames[way]) {
            const size_t used = strlen(bad);
            snprintf(bad + used, sizeof bad - used, "%s: %d quadros diferentes, %llu pontos, até %d, desde a cena %d; ", names[way], frames[way], (unsigned long long)wrong[way], most[way], where[way]);
        }
    if (*bad || unsure || apart > POINTS / 1000 * SCENES) {
        char all[900];
        snprintf(all, sizeof all, "%s%d cenas incertas; %s", bad, unsure, times);
        check_failed("compilador", 0, all, 1, 0);
    }
    CHECK_EQ(plain_scenes, 0);
    test_note("%d quadros de %d cenas, todos iguais; sem otimizações e novo: %s; compilar %.0f %.0f ms", drawn, SCENES, times, compiling[SLOW], compiling[SLOW + 1]);
    return 0;
}
