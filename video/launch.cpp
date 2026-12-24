// SPDX-License-Identifier: GPL-2.0-or-later
#include "launch.h"
#include "shaders.h"
#include <cstdlib>
#include <deko3d.h>
#include <initializer_list>
#include <pthread.h>

namespace {
constexpr uint32_t Runs = 64, Groups = 3, Threads = 64, Numbers = Groups * Threads, Bytes = Numbers * 4;
const char source[] = R"(#version 430
layout(local_size_x = 64) in;
layout(std140, binding = 0) uniform First { uvec4 first; };
layout(std140, binding = 3) uniform Second { uvec4 second; };
layout(std430, binding = 1) readonly buffer From { uint from[]; };
layout(std430, binding = 5) buffer To { uint to[]; };
void main() {
    uint i = gl_GlobalInvocationID.x;
    to[i] = from[i] * first.y + second.z + gl_NumWorkGroups.x * 1000u + gl_WorkGroupID.x * 100000u + uint(from.length());
}
)";
uint32_t Input(uint32_t i) { return i * 2654435761u; }
uint32_t Answer(uint32_t i, uint32_t run) { return Input(i) * (run + 3) + 77 + Groups * 1000 + i / Threads * 100000 + Numbers; }

struct Test { double* ns; const char* problem; bool works; };
void Quiet(void*, const char*, DkResult, const char*) {}

void* Run(void* argument) {
    Test& test = *static_cast<Test*>(argument);
    size_t size = 0;
    char messages[256];
    void* const module = shader_compile(source, SHADER_COMPUTE, &size, messages, sizeof messages);
    if (!module) { test.problem = "o shader não compilou"; return nullptr; }
    DkDeviceMaker device_maker;
    dkDeviceMakerDefaults(&device_maker);
    device_maker.cbDebug = Quiet;
    const DkDevice device = dkDeviceCreate(&device_maker);
    const auto block = [&](uint32_t bytes, uint32_t flags) {
        DkMemBlockMaker maker;
        dkMemBlockMakerDefaults(&maker, device, (bytes + DK_MEMBLOCK_ALIGNMENT - 1) & ~(DK_MEMBLOCK_ALIGNMENT - 1));
        maker.flags = flags | DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
        return dkMemBlockCreate(&maker);
    };
    /* Data: the clocks, the input, the uniform blocks, then the outputs and the descriptions */
    constexpr uint32_t InputAt = 0x100, FirstAt = 0x1000, SecondAt = FirstAt + 256 * Runs, OutputAt = 0x10000, OutputRoom = 0x400, JobsAt = OutputAt + 2 * Runs * OutputRoom;
    static_assert(Bytes <= OutputRoom && SecondAt + 256 <= OutputAt && InputAt + Bytes <= FirstAt);
    const DkMemBlock code = block(uint32_t(size) + DK_SHADER_CODE_UNUSABLE_SIZE, DkMemBlockFlags_Code), commands = block(0x20000, 0), data = block(JobsAt + Runs * Video::JobRoom, 0);
    uint8_t* const bytes = static_cast<uint8_t*>(dkMemBlockGetCpuAddr(data));
    const DkGpuAddr at = dkMemBlockGetGpuAddr(data);
    memset(bytes, 0, JobsAt);
    for (uint32_t i = 0; i < Numbers; ++i) reinterpret_cast<uint32_t*>(bytes + InputAt)[i] = Input(i);
    for (uint32_t run = 0; run < Runs; ++run) reinterpret_cast<uint32_t*>(bytes + FirstAt + 256 * run)[1] = run + 3;
    reinterpret_cast<uint32_t*>(bytes + SecondAt)[2] = 77;
    memcpy(dkMemBlockGetCpuAddr(code), module, size);
    free(module);
    DkShaderMaker shader_maker;
    dkShaderMakerDefaults(&shader_maker, code, 0);
    DkShader shader;
    dkShaderInitialize(&shader, &shader_maker);
    Video::Program program;
    static_assert(sizeof program <= sizeof shader);
    memcpy(&program, &shader, sizeof program);
    if (!program.Fits()) { test.problem = "o shader não cabe"; return nullptr; }

    DkCmdBufMaker cmd_maker;
    dkCmdBufMakerDefaults(&cmd_maker, device);
    const DkCmdBuf cmd = dkCmdBufCreate(&cmd_maker);
    dkCmdBufAddMemory(cmd, commands, 0, 0x20000);
    DkQueueMaker queue_maker;
    dkQueueMakerDefaults(&queue_maker, device);
    queue_maker.flags = DkQueueFlags_Graphics | DkQueueFlags_Compute;
    queue_maker.perWarpScratchMemorySize = Video::Program::Scratch;
    const DkQueue queue = dkQueueCreate(&queue_maker);
    const auto clock = [&](uint32_t i) {
        dkCmdBufBarrier(cmd, DkBarrier_Primitives, DkInvalidateFlags_Image | DkInvalidateFlags_Shader);
        dkCmdBufReportCounter(cmd, DkCounter_Timestamp, at + 16 * i);
    };
    dkCmdBufBarrier(cmd, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_Shader | DkInvalidateFlags_L2Cache);
    DkShader const* const one = &shader;
    dkCmdBufBindShaders(cmd, DkStageFlag_Compute, &one, 1);
    dkCmdBufBindStorageBuffer(cmd, DkStage_Compute, 1, at + InputAt, Bytes);
    dkCmdBufBindUniformBuffer(cmd, DkStage_Compute, 3, at + SecondAt, 256);
    for (uint32_t way = 0; way < 2; ++way) {
        clock(way);
        for (uint32_t run = 0; run < Runs; ++run) {
            const DkGpuAddr first = at + FirstAt + 256 * run, to = at + OutputAt + (way * Runs + run) * OutputRoom;
            if (!way) {
                dkCmdBufBindUniformBuffer(cmd, DkStage_Compute, 0, first, 256);
                dkCmdBufBindStorageBuffer(cmd, DkStage_Compute, 5, to, Bytes);
                dkCmdBufDispatchCompute(cmd, Groups, 1, 1);
                continue;
            }
            Video::Job job(program, {Groups, 1, 1});
            job.Uniform(0, first, 256);
            job.Uniform(3, at + SecondAt, 256);
            job.Storage(1, at + InputAt, Bytes);
            job.Storage(5, to, Bytes);
            const uint32_t place = JobsAt + run * Video::JobRoom;
            job.Lives(at + place);
            memcpy(bytes + place, &job, sizeof job);
            const Video::Launch launch(at + place);
            dkCmdBufReplayCmds(cmd, launch.words, 3);
        }
    }
    clock(2);
    DkFence fence = {};
    dkCmdBufSignalFence(cmd, &fence, true);
    dkQueueSubmitCommands(queue, dkCmdBufFinishList(cmd));
    dkQueueFlush(queue);
    if (dkFenceWait(&fence, 500000000) != DkResult_Success) { test.problem = "a placa não respondeu"; return nullptr; } // what it has stays with it
    for (uint32_t run = 0; run < 2 * Runs; ++run) {
        const uint32_t* const got = reinterpret_cast<const uint32_t*>(bytes + OutputAt + run * OutputRoom);
        for (uint32_t i = 0; i < Numbers; ++i) if (got[i] != Answer(i, run % Runs)) { test.problem = run < Runs ? "o deko3d deu outro resultado" : "deu outro resultado"; return nullptr; }
    }
    uint64_t times[6];
    memcpy(times, bytes, sizeof times);
    for (int way = 0; way < 2; ++way) test.ns[way] = double(dkTimestampToNs(times[2 * way + 3] - times[2 * way + 1])) / Runs;
    test.works = true;
    dkQueueDestroy(queue);
    dkCmdBufDestroy(cmd);
    for (const DkMemBlock done : {data, commands, code}) dkMemBlockDestroy(done);
    dkDeviceDestroy(device);
    return nullptr;
}
} // namespace

bool Video::LaunchWorks(double (&ns)[2], const char*& problem) {
    Test test = {ns, nullptr, false};
    pthread_attr_t attributes;
    pthread_t thread;
    pthread_attr_init(&attributes);
    pthread_attr_setstacksize(&attributes, 2 << 20); // for the compiler
    const bool started = !pthread_create(&thread, &attributes, Run, &test);
    pthread_attr_destroy(&attributes);
    if (started) pthread_join(thread, nullptr);
    problem = started ? test.problem : "sem thread";
    return test.works;
}
