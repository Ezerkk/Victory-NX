// SPDX-License-Identifier: GPL-2.0-or-later
// A computation, as the video card of the Switch reads it. deko3d sends these 832 bytes among the commands, for the card to
// write them in its own memory before each one; here the processor leaves them ready, and only says where they are.
// The fields are the ones of deko3d (source/maxwell/compute_qmd.h, driver_constbuf.h and gpu_compute.cpp, by fincs, zlib).
#pragma once
#include <cstdint>
#include <cstring>

namespace Video {

struct Program { // what a compiled shader says of itself: the DkShader of deko3d
    uint32_t magic, stage, id, constants_at; // the last one: of the numbers inside the shader, / 256
    uint32_t type, entry, registers, constants_offset, constants_size, scratch, threads[3], shared, low, high, returns, barriers, reserved[2];
    enum { Magic = 0x48534b44, Compute = 5, Scratch = 2048 }; // Scratch: what the queue has for each 32 threads, the usual of deko3d
    /* The ones that need more than that take turns to use it, and are left to deko3d */
    bool Fits() const { return magic == Magic && type == Compute && scratch <= Scratch; }
};
static_assert(sizeof(Program) == 80);

struct Job {
    enum { Uniforms = 16, Direct = 6, Storages = 16, NumbersAt = 256, NumbersSize = 768 }; // Direct: the ones that have a place in the description
    uint32_t card[64] = {};
    struct {
        uint32_t threads[3], groups[3], nothing[2];
        uint64_t uniforms[Uniforms];
        uint32_t textures[32], images[8];
        struct { uint64_t at; uint32_t size, nothing; } storages[Storages];
    } numbers = {}; // the block 0 of the shader

    Job(const Program& p, const uint32_t (&groups)[3]) {
        card[6] = 1 << 6;   // the caches may keep what it reads
        card[8] = p.entry;
        card[11] = 1 << 26; // no limit of calls
        card[12] = groups[0];
        card[13] = groups[1] | groups[2] << 16;
        card[17] = p.shared;
        card[18] = 7 | 1 << 4 | p.threads[0] << 16; // the version of all this: 1.7
        card[19] = p.threads[1] | p.threads[2] << 16;
        card[20] = 3u << 29; // 48 KiB
        card[45] = p.low | p.barriers << 27;
        card[46] = p.high | p.registers << 24;
        card[47] = p.returns;
        memcpy(numbers.threads, p.threads, sizeof numbers.threads);
        memcpy(numbers.groups, groups, sizeof numbers.groups);
        Block(1, uint64_t(p.constants_at) << 8, (p.constants_size + 255) & ~255u);
    }
    void Block(uint32_t i, uint64_t at, uint32_t size) {
        if (!size) return;
        card[20] |= 1u << i;
        card[29 + 2 * i] = uint32_t(at);
        card[30 + 2 * i] = uint32_t(at >> 32) | size << 15;
    }
    void Uniform(uint32_t i, uint64_t at, uint32_t size) {
        numbers.uniforms[i] = at;
        if (i < Direct) Block(i + 2, at, size);
    }
    void Storage(uint32_t i, uint64_t at, uint32_t size) { numbers.storages[i] = {at, size, 0}; }
    void Lives(uint64_t at) { Block(0, at + NumbersAt, NumbersSize); } // the last thing: where it will be, a multiple of 256
};
static_assert(sizeof(Job) == 832);
constexpr uint32_t JobRoom = Job::NumbersAt + Job::NumbersSize;

/* The commands: where it is, and go */
struct Launch {
    uint32_t words[3];
    explicit Launch(uint64_t at) : words{0x200120ad, uint32_t(at >> 8), 0x800320af} {}
};

/* Does a computation started like this give the same as one of deko3d? In a queue of its own, that is left behind if it does
 * not. ns: how long each one takes, by deko3d and like this. */
bool LaunchWorks(double (&ns)[2], const char*& problem);

} // namespace Video
