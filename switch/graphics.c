/* SPDX-License-Identifier: GPL-2.0-or-later
 * The smallest deko3d renderer that covers what the port needs first: shaders compiled by UAM, a texture
 * upload, descriptors, uniforms and the swap chain. */
#include "graphics.h"
#include "page.h"
#include "commands.h"
#include <deko3d.h>
#include <stdio.h>
#include <string.h>
#include <switch.h>

enum { SLOTS = 3, CODE_SIZE = 64 * 1024, COMMAND_SIZE = 64 * 1024, UPLOAD_COMMAND_SIZE = 16 * 1024 };
/* Offsets in the data block: one uniform buffer per slot, then the two descriptors */
enum { IMAGE_DESCRIPTOR = SLOTS * DK_UNIFORM_BUF_ALIGNMENT, SAMPLER_DESCRIPTOR = IMAGE_DESCRIPTOR + DK_UNIFORM_BUF_ALIGNMENT };
enum { PAGE_BYTES = PAGE_WIDTH * PAGE_HEIGHT * 4 };

static DkDevice device;
static DkQueue queue;
static DkSwapchain swapchain;
static DkMemBlock frame_memory, code_memory, data_memory, command_memory, upload_command_memory, pixel_memory, page_memory;
static DkImage frames[SLOTS], page_image;
static DkShader shaders[4];
static DkCmdBuf commands, upload_commands;
static DkCmdList draw[SLOTS];

static uint32_t align(uint32_t size, uint32_t to) { return (size + to - 1) & ~(to - 1); }

static DkMemBlock allocate(uint32_t size, uint32_t flags) {
    DkMemBlockMaker maker;
    dkMemBlockMakerDefaults(&maker, device, align(size, DK_MEMBLOCK_ALIGNMENT));
    maker.flags = flags;
    return dkMemBlockCreate(&maker);
}

static DkCmdBuf command_buffer(DkMemBlock memory, uint32_t size) {
    DkCmdBufMaker maker;
    dkCmdBufMakerDefaults(&maker, device);
    DkCmdBuf buffer = dkCmdBufCreate(&maker);
    dkCmdBufAddMemory(buffer, memory, 0, size);
    return buffer;
}

static bool load_shaders(void) {
    static const char *const names[] = {"page_vsh", "page_fsh", "triangle_vsh", "triangle_fsh"};
    uint32_t offset = 0;
    for (unsigned i = 0; i < 4; ++i) {
        char path[64];
        snprintf(path, sizeof path, "romfs:/shaders/%s.dksh", names[i]);
        FILE *file = fopen(path, "rb");
        if (!file) return false;
        /* the end of a code block cannot hold code */
        uint32_t room = CODE_SIZE - DK_SHADER_CODE_UNUSABLE_SIZE - offset;
        uint32_t size = (uint32_t)fread((char *)dkMemBlockGetCpuAddr(code_memory) + offset, 1, room, file);
        bool whole = size && fgetc(file) == EOF;
        fclose(file);
        if (!whole) return false;
        DkShaderMaker maker;
        dkShaderMakerDefaults(&maker, code_memory, offset);
        dkShaderInitialize(&shaders[i], &maker);
        if (!dkShaderIsValid(&shaders[i])) return false;
        offset += align(size, DK_SHADER_CODE_ALIGNMENT);
    }
    return true;
}

static void create_images(void) {
    DkImageLayoutMaker maker;
    DkImageLayout layout;
    dkImageLayoutMakerDefaults(&maker, device);
    maker.format = DkImageFormat_RGBA8_Unorm;
    maker.dimensions[0] = PAGE_WIDTH;
    maker.dimensions[1] = PAGE_HEIGHT;
    dkImageLayoutInitialize(&layout, &maker);
    page_memory = allocate(align((uint32_t)dkImageLayoutGetSize(&layout), dkImageLayoutGetAlignment(&layout)),
                           DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image);
    dkImageInitialize(&page_image, &layout, page_memory, 0);

    maker.flags = DkImageFlags_UsageRender | DkImageFlags_UsagePresent | DkImageFlags_HwCompression;
    dkImageLayoutInitialize(&layout, &maker);
    uint32_t size = align((uint32_t)dkImageLayoutGetSize(&layout), dkImageLayoutGetAlignment(&layout));
    frame_memory = allocate(SLOTS * size, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image);
    DkImage const *images[SLOTS];
    for (uint32_t i = 0; i < SLOTS; ++i) {
        dkImageInitialize(&frames[i], &layout, frame_memory, i * size);
        images[i] = &frames[i];
    }
    DkSwapchainMaker chain;
    dkSwapchainMakerDefaults(&chain, device, nwindowGetDefault(), images, SLOTS);
    swapchain = dkSwapchainCreate(&chain);
}

static void write_descriptors(void) {
    char *data = dkMemBlockGetCpuAddr(data_memory);
    DkImageView view;
    dkImageViewDefaults(&view, &page_image);
    dkImageDescriptorInitialize((DkImageDescriptor *)(data + IMAGE_DESCRIPTOR), &view, false, false);
    DkSampler sampler;
    dkSamplerDefaults(&sampler);
    dkSamplerDescriptorInitialize((DkSamplerDescriptor *)(data + SAMPLER_DESCRIPTOR), &sampler);
}

/* One command list per image of the swap chain, recorded once. */
static void record(unsigned slot) {
    DkGpuAddr data = dkMemBlockGetGpuAddr(data_memory), uniform = data + slot * DK_UNIFORM_BUF_ALIGNMENT;
    DkImageView view;
    dkImageViewDefaults(&view, &frames[slot]);
    dkCmdBufBindRenderTarget(commands, &view, NULL);
    DkViewport viewport = {0, 0, PAGE_WIDTH, PAGE_HEIGHT, 0, 1};
    DkScissor scissor = {0, 0, PAGE_WIDTH, PAGE_HEIGHT};
    dkCmdBufSetViewports(commands, 0, &viewport, 1);
    dkCmdBufSetScissors(commands, 0, &scissor, 1);
    DkRasterizerState rasterizer;
    DkColorState color;
    DkColorWriteState color_write;
    DkDepthStencilState depth;
    dkRasterizerStateDefaults(&rasterizer);
    rasterizer.cullMode = DkFace_None; /* the page triangle is clockwise */
    dkColorStateDefaults(&color);
    dkColorWriteStateDefaults(&color_write);
    dkDepthStencilStateDefaults(&depth);
    depth.depthTestEnable = depth.depthWriteEnable = false; /* there is no depth buffer */
    dkCmdBufBindRasterizerState(commands, &rasterizer);
    dkCmdBufBindColorState(commands, &color);
    dkCmdBufBindColorWriteState(commands, &color_write);
    dkCmdBufBindDepthStencilState(commands, &depth);
    dkCmdBufBindImageDescriptorSet(commands, data + IMAGE_DESCRIPTOR, 1);
    dkCmdBufBindSamplerDescriptorSet(commands, data + SAMPLER_DESCRIPTOR, 1);
    /* the CPU rewrites the uniforms between frames */
    dkCmdBufBarrier(commands, DkBarrier_None, DkInvalidateFlags_Shader);
    dkCmdBufBindUniformBuffer(commands, DkStage_Vertex, 0, uniform, DK_UNIFORM_BUF_ALIGNMENT);
    dkCmdBufBindUniformBuffer(commands, DkStage_Fragment, 0, uniform, DK_UNIFORM_BUF_ALIGNMENT);
    dkCmdBufBindTexture(commands, DkStage_Fragment, 0, dkMakeTextureHandle(0, 0));
    for (unsigned i = 0; i < 4; i += 2) {
        DkShader const *pair[] = {&shaders[i], &shaders[i + 1]};
        dkCmdBufBindShaders(commands, DkStageFlag_GraphicsMask, pair, 2);
        dkCmdBufDraw(commands, DkPrimitive_Triangles, 3, 1, 0, 0);
    }
    draw[slot] = dkCmdBufFinishList(commands);
}

bool graphics_start(void) {
    DkDeviceMaker maker;
    dkDeviceMakerDefaults(&maker);
    device = dkDeviceCreate(&maker);
    const uint32_t shared = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
    code_memory = allocate(CODE_SIZE, shared | DkMemBlockFlags_Code);
    if (!load_shaders()) return false;
    data_memory = allocate(DK_MEMBLOCK_ALIGNMENT, shared);
    memset(dkMemBlockGetCpuAddr(data_memory), 0, DK_MEMBLOCK_ALIGNMENT);
    command_memory = allocate(COMMAND_SIZE, shared);
    upload_command_memory = allocate(UPLOAD_COMMAND_SIZE, shared);
    pixel_memory = allocate(PAGE_BYTES, shared);
    commands = command_buffer(command_memory, COMMAND_SIZE);
    upload_commands = command_buffer(upload_command_memory, UPLOAD_COMMAND_SIZE);
    create_images();
    write_descriptors();
    for (unsigned i = 0; i < SLOTS; ++i) record(i);
    DkQueueMaker queue_maker;
    dkQueueMakerDefaults(&queue_maker, device);
    queue_maker.flags = DkQueueFlags_Graphics;
    queue = dkQueueCreate(&queue_maker);
    return true;
}

uint32_t *graphics_page(void) { return dkMemBlockGetCpuAddr(pixel_memory); }

void graphics_update_page(void) {
    dkQueueWaitIdle(queue); /* the previous upload may still be using the commands */
    commands_clear(upload_commands);
    DkImageView view;
    dkImageViewDefaults(&view, &page_image);
    DkCopyBuf source = {dkMemBlockGetGpuAddr(pixel_memory), 0, 0};
    DkImageRect whole = {0, 0, 0, PAGE_WIDTH, PAGE_HEIGHT, 1};
    dkCmdBufCopyBufferToImage(upload_commands, &source, &view, &whole, 0);
    dkCmdBufBarrier(upload_commands, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_Descriptors);
    dkQueueSubmitCommands(queue, dkCmdBufFinishList(upload_commands));
    dkQueueWaitIdle(queue); /* the caller may draw on the page again */
}

void graphics_frame(float seconds) {
    int slot = dkQueueAcquireImage(queue, swapchain);
    /* The GPU may still be on an older frame with this slot: at worst the animation is a frame off. */
    memcpy((char *)dkMemBlockGetCpuAddr(data_memory) + slot * DK_UNIFORM_BUF_ALIGNMENT, &seconds, sizeof seconds);
    dkQueueSubmitCommands(queue, draw[slot]);
    dkQueuePresentImage(queue, swapchain, slot);
}

void graphics_stop(void) {
    dkQueueWaitIdle(queue);
    dkQueueDestroy(queue);
    commands_destroy(upload_commands);
    commands_destroy(commands);
    dkSwapchainDestroy(swapchain);
    DkMemBlock blocks[] = {frame_memory, page_memory, pixel_memory, upload_command_memory, command_memory, data_memory, code_memory};
    for (unsigned i = 0; i < sizeof blocks / sizeof *blocks; ++i) dkMemBlockDestroy(blocks[i]);
    dkDeviceDestroy(device);
}
