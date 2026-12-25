/* SPDX-License-Identifier: GPL-2.0-or-later
 * The shaders of tests/shaders, written for the PS4's video card, on the one of the console: the numbers that they compute
 * and every pixel that they draw. First as devkitPro's uam made them on the PC, and then translated and compiled here. */
#include "../tests/shaders/test_shaders.h"
#include "../tests/check.h"
#include "commands.h"
#include <deko3d.h>
#include <malloc.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

void test_note(const char *format, ...) __attribute__((format(printf, 1, 2)));

/* What the PC made of the same shaders: deko3d's code */
alignas(8) static const unsigned char sums_code[] = {
#embed "sums.dksh"
};
alignas(8) static const unsigned char steps_code[] = {
#embed "steps.dksh"
};
alignas(8) static const unsigned char groups_code[] = {
#embed "groups.dksh"
};
alignas(8) static const unsigned char corner_code[] = {
#embed "corner.dksh"
};
alignas(8) static const unsigned char plain_code[] = {
#embed "plain.dksh"
};
alignas(8) static const unsigned char picture_code[] = {
#embed "picture.dksh"
};
alignas(8) static const unsigned char light_code[] = {
#embed "light.dksh"
};
alignas(8) static const unsigned char half_code[] = {
#embed "half.dksh"
};
alignas(8) static const unsigned char bones_code[] = {
#embed "bones.dksh"
};
alignas(8) static const unsigned char far_code[] = {
#embed "far.dksh"
};
typedef struct { const void *code; size_t size; } Module;
static const Module from_pc[SHADERS] = {
    {sums_code, sizeof sums_code}, {steps_code, sizeof steps_code}, {groups_code, sizeof groups_code},
    {corner_code, sizeof corner_code}, {plain_code, sizeof plain_code}, {picture_code, sizeof picture_code}, {light_code, sizeof light_code},
    {half_code, sizeof half_code}, {bones_code, sizeof bones_code}, {far_code, sizeof far_code},
};

/* ---- The translator, with a stack for it ---- */
static uint8_t *memory;
static const uint32_t *in;
static uint32_t *out;
static char errors[SHADERS][256];
static Module from_here[SHADERS], nearer[SHADERS]; /* nearer: the ones that compute, with SHADER_NEAR */
static double translating, compiling; /* milliseconds, the six */
static void *translate(void *unused) {
    (void)unused;
    for (int i = 0; i < SHADERS; ++i) {
        const u64 start = armGetSystemTick();
        char *glsl = test_shader_glsl(i, errors[i], sizeof errors[i]);
        const u64 middle = armGetSystemTick();
        translating += (double)armTicksToNs(middle - start) / 1e6;
        if (!glsl) continue;
        from_here[i].code = shader_compile(glsl, test_shaders[i].stage, &from_here[i].size, errors[i], sizeof errors[i]);
        compiling += (double)armTicksToNs(armGetSystemTick() - middle) / 1e6;
        nearer[i] = from_here[i];
        if (test_shaders[i].stage == SHADER_COMPUTE) {
            char *longer = realloc(glsl, strlen(glsl) + sizeof SHADER_NEAR);
            if (longer) glsl = strcat(longer, SHADER_NEAR);
            nearer[i].code = longer ? shader_compile(glsl, SHADER_COMPUTE, &nearer[i].size, errors[i], sizeof errors[i]) : NULL;
        }
        free(glsl);
    }
    return NULL;
}
static int test_translator(void) {
    memory = memalign(256, TEST_MEMORY);
    CHECK(memory);
    test_shaders_start(memory, &in, &out);
    pthread_attr_t attributes;
    pthread_t thread;
    pthread_attr_init(&attributes);
    pthread_attr_setstacksize(&attributes, 2 << 20);
    CHECK_EQ(pthread_create(&thread, &attributes, translate, NULL), 0);
    pthread_join(thread, NULL);
    pthread_attr_destroy(&attributes);
    for (int i = 0; i < SHADERS; ++i)
        if (!from_here[i].code || !nearer[i].code) check_failed(test_shaders[i].name, 0, errors[i], 0, 1);
    return 0;
}

/* ---- The video card ---- */
static const char *origin; /* of the shaders, for the messages */
enum { SIDE = 64, TEXELS = 16, BLOCK = 1 << 16, DRAWN = SIDE * SIDE * 4 };
enum { BONES = 8, FAR = 9, IN = 0, OUT = 0x1000, CONSTANTS = 0x2000, CORNERS = 0x2100, IMAGE_AT = 0x2200, SAMPLER_AT = 0x2300, PICTURE = 0x3000, PIXELS = 0x4000 }; /* in data */
static DkDevice device;
static DkQueue queue;
static DkCmdBuf commands;
static DkMemBlock code, data, command_memory, image_memory;
static DkShader shaders[SHADERS];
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
    return dkMemBlockCreate(&maker);
}
static uint32_t image(DkImage *to, uint32_t side, uint32_t use, uint32_t at) { /* where the next one can be */
    DkImageLayoutMaker maker;
    DkImageLayout layout;
    dkImageLayoutMakerDefaults(&maker, device);
    maker.flags = use;
    maker.format = DkImageFormat_RGBA8_Unorm;
    maker.dimensions[0] = maker.dimensions[1] = side;
    dkImageLayoutInitialize(&layout, &maker);
    const uint32_t alignment = dkImageLayoutGetAlignment(&layout);
    at = (at + alignment - 1) & ~(alignment - 1);
    dkImageInitialize(to, &layout, image_memory, at);
    return at + (uint32_t)dkImageLayoutGetSize(&layout);
}
static void run(void) {
    dkQueueSubmitCommands(queue, dkCmdBufFinishList(commands));
    dkQueueWaitIdle(queue);
    dkCmdBufClear(commands);
}

static void start(const Module *compiled) {
    const uint32_t shared = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
    DkDeviceMaker device_maker;
    dkDeviceMakerDefaults(&device_maker);
    device_maker.cbDebug = complain;
    device = dkDeviceCreate(&device_maker);
    code = block(BLOCK, shared | DkMemBlockFlags_Code);
    data = block(BLOCK, shared);
    command_memory = block(BLOCK, shared);
    image_memory = block(4 * BLOCK, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image);
    bytes = dkMemBlockGetCpuAddr(data);
    address = dkMemBlockGetGpuAddr(data);
    memset(bytes, 0, BLOCK);
    uint32_t at = 0;
    for (int i = 0; i < SHADERS; ++i) {
        memcpy((uint8_t *)dkMemBlockGetCpuAddr(code) + at, compiled[i].code, compiled[i].size);
        DkShaderMaker maker;
        dkShaderMakerDefaults(&maker, code, at);
        dkShaderInitialize(&shaders[i], &maker);
        at += ((uint32_t)compiled[i].size + DK_SHADER_CODE_ALIGNMENT - 1) & ~(DK_SHADER_CODE_ALIGNMENT - 1);
    }
    DkCmdBufMaker command_maker;
    dkCmdBufMakerDefaults(&command_maker, device);
    commands = dkCmdBufCreate(&command_maker);
    dkCmdBufAddMemory(commands, command_memory, 0, BLOCK);
    DkQueueMaker queue_maker;
    dkQueueMakerDefaults(&queue_maker, device);
    queue = dkQueueCreate(&queue_maker);
    image(&texture, TEXELS, 0, image(&target, SIDE, DkImageFlags_UsageRender, 0));
}
static void stop(void) {
    dkQueueWaitIdle(queue);
    dkQueueDestroy(queue);
    dkCmdBufDestroy(commands);
    dkMemBlockDestroy(image_memory);
    dkMemBlockDestroy(command_memory);
    dkMemBlockDestroy(data);
    dkMemBlockDestroy(code);
    dkDeviceDestroy(device);
}

static int test_compute(void) {
    static const int compared[] = {0, 1, 2, BONES, FAR};
    for (int turn = 0; turn < 5; ++turn) {
        const int which = compared[turn], room = which == FAR ? NUMBERS - GROUP : NUMBERS; /* the last group writes past the end */
        memcpy(bytes + IN, in, NUMBERS * 4);
        memset(bytes + OUT, 0xee, NUMBERS * 4);
        DkShader const *const one[] = {&shaders[which]};
        dkCmdBufBarrier(commands, DkBarrier_Full, DkInvalidateFlags_Shader | DkInvalidateFlags_L2Cache);
        dkCmdBufBindShaders(commands, DkStageFlag_Compute, one, 1);
        dkCmdBufBindStorageBuffer(commands, DkStage_Compute, 0, address + IN, NUMBERS * 4);
        dkCmdBufBindStorageBuffer(commands, DkStage_Compute, 1, address + OUT, (uint32_t)room * 4);
        dkCmdBufDispatchCompute(commands, NUMBERS / GROUP / (which == BONES ? 4 : 1), 1, 1);
        run();
        for (int i = 0; i < NUMBERS; ++i) {
            uint32_t got;
            memcpy(&got, bytes + OUT + 4 * i, 4);
            const uint32_t wanted = i < room ? test_shader_answer(which, in, i) : 0xeeeeeeee;
            if (got != wanted) {
                char where[64];
                snprintf(where, sizeof where, "conta, shader %s", origin);
                check_failed(test_shaders[which].name, i, where, got, wanted);
            }
        }
    }
    return 0;
}

static void texel(int x, int y, uint8_t *to) {
    const uint8_t color[4] = {(uint8_t)(x * 17), (uint8_t)(y * 17), (x ^ y) & 1 ? 255 : 0, (x / 4 + y / 4) & 1 ? 255 : 0};
    memcpy(to, color, 4);
}
/* A triangle that covers everything, with the shader of pixels `which`. The corners go through the vertex shader and
 * what the CPU would do with each pixel is in the comparison. */
static int test_draw(int which) {
    static const float corners[3][6] = {{-2.5f, -2, 0, 0, 0.25f, 1}, {5.5f, -2, 2, 0, 0.25f, 1}, {-2.5f, 6, 0, 2, 0.25f, 1}};
    memcpy(bytes + CORNERS, corners, sizeof corners);
    memcpy(bytes + CONSTANTS, (const float[]){0.5f, 0.5f, 0.25f, 0}, 16);
    for (int i = 0; i < TEXELS * TEXELS; ++i) texel(i % TEXELS, i / TEXELS, bytes + PICTURE + 4 * i);
    DkImageView view, picture;
    dkImageViewDefaults(&view, &target);
    dkImageViewDefaults(&picture, &texture);
    dkImageDescriptorInitialize((DkImageDescriptor *)(bytes + IMAGE_AT), &picture, false, false);
    DkSampler sampler;
    dkSamplerDefaults(&sampler); /* the nearest one, and it repeats */
    sampler.wrapMode[0] = sampler.wrapMode[1] = DkWrapMode_Repeat;
    dkSamplerDescriptorInitialize((DkSamplerDescriptor *)(bytes + SAMPLER_AT), &sampler);

    dkCmdBufBarrier(commands, DkBarrier_Full, DkInvalidateFlags_Shader | DkInvalidateFlags_L2Cache | DkInvalidateFlags_Descriptors | DkInvalidateFlags_Image);
    dkCmdBufCopyBufferToImage(commands, &(DkCopyBuf){address + PICTURE, 0, 0}, &picture, &(DkImageRect){0, 0, 0, TEXELS, TEXELS, 1}, 0);
    dkCmdBufBarrier(commands, DkBarrier_Full, DkInvalidateFlags_Image);
    dkCmdBufBindRenderTarget(commands, &view, NULL);
    dkCmdBufSetViewports(commands, 0, &(DkViewport){0, 0, SIDE, SIDE, 0, 1}, 1);
    dkCmdBufSetScissors(commands, 0, &(DkScissor){0, 0, SIDE, SIDE}, 1);
    dkCmdBufClearColorFloat(commands, 0, DkColorMask_RGBA, 0, 0, 1, 1);
    DkRasterizerState rasterizer;
    DkColorState color;
    DkColorWriteState color_write;
    DkDepthStencilState depth;
    dkRasterizerStateDefaults(&rasterizer);
    rasterizer.cullMode = DkFace_None;
    dkColorStateDefaults(&color);
    dkColorWriteStateDefaults(&color_write);
    dkDepthStencilStateDefaults(&depth);
    depth.depthTestEnable = depth.depthWriteEnable = false;
    dkCmdBufBindRasterizerState(commands, &rasterizer);
    dkCmdBufBindColorState(commands, &color);
    dkCmdBufBindColorWriteState(commands, &color_write);
    dkCmdBufBindDepthStencilState(commands, &depth);
    DkShader const *const pair[] = {&shaders[3], &shaders[which]};
    dkCmdBufBindShaders(commands, DkStageFlag_GraphicsMask, pair, 2);
    dkCmdBufBindUniformBuffer(commands, DkStage_Vertex, 2, address + CONSTANTS, 16);
    const DkVtxAttribState attributes[] = {{.bufferId = 0, .offset = 0, .size = DkVtxAttribSize_2x32, .type = DkVtxAttribType_Float},
                                           {.bufferId = 0, .offset = 8, .size = DkVtxAttribSize_4x32, .type = DkVtxAttribType_Float}};
    dkCmdBufBindVtxAttribState(commands, attributes, 2);
    dkCmdBufBindVtxBufferState(commands, &(DkVtxBufferState){24, 0}, 1);
    dkCmdBufBindVtxBuffer(commands, 0, address + CORNERS, sizeof corners);
    dkCmdBufBindImageDescriptorSet(commands, address + IMAGE_AT, 1);
    dkCmdBufBindSamplerDescriptorSet(commands, address + SAMPLER_AT, 1);
    dkCmdBufBindTexture(commands, DkStage_Fragment, 0, dkMakeTextureHandle(0, 0));
    dkCmdBufDraw(commands, DkPrimitive_Triangles, 3, 1, 0, 0);
    dkCmdBufBarrier(commands, DkBarrier_Full, DkInvalidateFlags_Image);
    dkCmdBufCopyImageToBuffer(commands, &view, &(DkImageRect){0, 0, 0, SIDE, SIDE, 1}, &(DkCopyBuf){address + PIXELS, 0, 0}, 0);
    run();

    for (int y = 0; y < SIDE; ++y)
        for (int x = 0; x < SIDE; ++x) {
            const float right = ((float)x + 0.5f) / SIDE, up = 1 - ((float)y + 0.5f) / SIDE;
            uint8_t wanted[4] = {(uint8_t)lroundf(right * 255), (uint8_t)lroundf(up * 255), 64, 255};
            if (which == 5) {
                texel((x + 8) & 15, (31 - y) & 15, wanted);
                if (wanted[3]) for (int i = 0; i < 3; ++i) wanted[i] = (uint8_t)lroundf((float)wanted[i] * right);
                else memcpy(wanted, (const uint8_t[]){0, 0, 255, 255}, 4); /* thrown away: what was there stays */
            }
            const uint8_t *got = bytes + PIXELS + 4 * (y * SIDE + x);
            for (int i = 0; i < 4; ++i)
                if (abs(got[i] - wanted[i]) > 1) {
                    char where[64];
                    snprintf(where, sizeof where, "ponto %d,%d cor %d, shader %s", x, y, i, origin);
                    check_failed(test_shaders[which].name, 0, where, got[i], wanted[i]);
                }
        }
    return 0;
}

/* What deko3d asks for while many computations are written, frame after frame, and nothing is sent: video/commands.h */
enum { FRAMES = 50, COMPUTATIONS = 70, MOST = 4096 };
static void *asked[MOST]; /* what was not given back */
static int asked_count, still;
static DkResult ask(void *unused, size_t alignment, size_t size, void **out) {
    (void)unused;
    const size_t least = alignment < 16 ? 16 : alignment;
    *out = asked_count < MOST ? memalign(least, (size + least - 1) & ~(least - 1)) : NULL;
    if (!*out) return DkResult_OutOfMemory;
    asked[asked_count++] = *out;
    ++still;
    return DkResult_Success;
}
static void give_back(void *unused, void *what) {
    (void)unused;
    for (int i = 0; what && i < asked_count; ++i)
        if (asked[i] == what) { asked[i] = NULL; --still; break; }
    free(what);
}
static int test_pieces(int *lost) {
    for (int corrected = 0; corrected < 2; ++corrected) {
        asked_count = still = 0;
        DkDeviceMaker device_maker;
        dkDeviceMakerDefaults(&device_maker);
        device_maker.cbDebug = complain;
        device_maker.cbAlloc = ask;
        device_maker.cbFree = give_back;
        device = dkDeviceCreate(&device_maker);
        command_memory = block(BLOCK, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
        const DkGpuAddr some = dkMemBlockGetGpuAddr(command_memory);
        DkCmdBufMaker maker;
        dkCmdBufMakerDefaults(&maker, device);
        const int before = still;
        commands = dkCmdBufCreate(&maker);
        dkCmdBufAddMemory(commands, command_memory, 0, BLOCK);
        int first = 0;
        for (int frame = 0; frame < FRAMES; ++frame) {
            for (int i = 0; i < COMPUTATIONS; ++i) {
                for (uint32_t k = 0; k < 4; ++k) dkCmdBufBindStorageBuffer(commands, DkStage_Compute, k, some, 256);
                dkCmdBufDispatchCompute(commands, 1, 1, 1);
            }
            dkCmdBufFinishList(commands);
            if (corrected) commands_clear(commands); else dkCmdBufClear(commands);
            if (!frame) first = asked_count;
        }
        const int more = asked_count - first;
        if (corrected) commands_destroy(commands); else dkCmdBufDestroy(commands);
        const int left = still - before;
        dkMemBlockDestroy(command_memory);
        dkDeviceDestroy(device);
        for (int i = 0; i < asked_count; ++i) free(asked[i]);
        if (corrected) { CHECK_EQ(more, 0); CHECK_EQ(left, 0); }
        else { CHECK(more > 0 && left > 0); *lost = more / (FRAMES - 1); }
    }
    return 0;
}

int test_gpu(void) {
    _Static_assert(PIXELS + DRAWN <= BLOCK, "data");
    int lost = 0;
    if (test_pieces(&lost)) return 1;
    if (test_translator()) return 1;
    for (int i = 0; i < 3; ++i) {
        origin = i > 1 ? "daqui, pelo cache de perto" : i ? "daqui" : "do PC";
        start(i > 1 ? nearer : i ? from_here : from_pc);
        if (test_compute() || test_draw(4) || test_draw(5)) return 1;
        stop();
    }
    for (int i = 0; i < SHADERS; ++i) {
        if (nearer[i].code != from_here[i].code) free((void *)nearer[i].code);
        free((void *)from_here[i].code);
    }
    free(memory);
    test_note("%d feitos aqui: traduzir %.0f ms, compilar %.0f ms; %d contas e %d pontos certos; o deko3d sozinho perde %d KiB em cada %d contas, e agora nenhum", SHADERS, translating, compiling,
              3 * 4 * NUMBERS, 3 * 2 * SIDE * SIDE, lost, COMPUTATIONS);
    return 0;
}
