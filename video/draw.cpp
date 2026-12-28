// SPDX-License-Identifier: GPL-2.0-or-later
// What the PS4's video card is asked to draw, drawn by the one of the Switch with deko3d. Only for the Switch.
// Adapted from switch/gpulib/shim of OlympusPort, by KaueSantosOFC (gow3_render.cpp, gow3_render_dk.cpp and
// gow3_render_common.cpp), where the rules of shadPS4 (vk_rasterizer.cpp, vk_pipeline_cache.cpp) come from.
//
// The memory of the program may be anywhere and come and go, so the video card never reads it: what a draw needs is copied
// to a ring, or to a place where it stays while the program does not change it, and textures to images. What it computes
// stays in its own memory, and who asks for that place later reads it there.
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <csetjmp>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <sys/stat.h>
#include <vector>
#include <deko3d.h>
#include <magic_enum/magic_enum.hpp>
#include "../external/limitlessnx/include/limitless/fg.h"
#include "shader_recompiler/frontend/decode.h"
#include "shader_recompiler/frontend/fetch_shader.h"
#include "between.h"
#include "buttons.h"
#include "changes.h"
#include "commands.h"
#include "constants.h"
#include "corners.h"
#include "dds.h"
#include "fault.h"
#include "filter.h"
#include "glsl.h"
#include "indices.h"
#include "fill.h"
#include "looks.h"
#include "once.h"
#include "outputs.h"
#include "pack.h"
#include "probe.h"
#include "saved.h"
#include "scale.h"
#include "texture.h"
#include "translate.h"
#include "trial.h"
#include "video.h"
#include "video_core/amdgpu/resource.h"

extern "C" uint32_t nvGpuChannelGetErrorInfo(void* channel, void* error); // of libnx: 32 words

namespace {

using AmdGpu::Regs;
using Shader::HwStage;

constexpr uint32_t Slots = 2, CommandBytes = 8 << 20, RingBytes = 48 << 20, CodeBytes = 48 << 20, ImageBlock = 32 << 20;
constexpr uint32_t Descriptors = 4096, Samplers = 1024, MostTargets = 8, MostInputs = 16, MostBuffer = 1 << 20, MostComputed = 16 << 20, Slack = 256, MostUnits = 32, ScreenWidth = 1280, ScreenHeight = 720;

void (*say)(const char*);
std::string folder; // for the shaders that are ready
Video::Pack modules, translations; // what is in it: compiled, by the hash of the GLSL; and Shaders::Save, by the key of `ready`
DkDevice device;
DkQueue queue;
DkCmdBuf cmd;
DkSwapchain swapchain;
DkMemBlock swap_memory, code_memory, table_memory, constant_memory;
/* With two, one on the screen and one in line, who draws could only go on after the video card ended the frame before and the
 * screen changed */
constexpr uint32_t ScreenImages = 3, MoreScreenImages = 5; // the second one with frames made between: they come two at a time
void* screen_window;
uint32_t swap_width = ScreenWidth, swap_height = ScreenHeight; // of its images
DkImage swap_images[MoreScreenImages];
uint32_t code_used;
VideoStats stats;

void Say(const char* format, ...) __attribute__((format(printf, 1, 2)));
void Say(const char* format, ...) {
    static unsigned said;
    if (!say || ++said > 200) return;
    char text[400];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(text, sizeof text, format, arguments);
    va_end(arguments);
    say(text);
}
/* deko3d looks at what it is asked before it does it, and would stop the program: only that draw stops, and the next ones
 * tell what else is wrong. */
jmp_buf refused;
bool may_refuse;
void Complain(void*, const char* context, DkResult result, const char* message) {
    if (result == DkResult_Success) return;
    ++stats.refused;
    Say("deko3d: %s: %s (%d)", context, message ? message : "", int(result));
    if (std::exchange(may_refuse, false)) longjmp(refused, 1);
}
uint64_t Mix(uint64_t hash, uint64_t value) { return (hash ^ value) * 0x100000001b3 ^ hash >> 31; }
uint64_t Hash(const void* data, size_t size) {
    uint64_t hash = size * 0x9e3779b97f4a7c15, word;
    const uint8_t* bytes = static_cast<const uint8_t*>(data);
    for (; size >= 8; size -= 8, bytes += 8) { memcpy(&word, bytes, 8); hash = Mix(hash, word); }
    for (; size; --size) hash = Mix(hash, *bytes++);
    return hash;
}
bool Readable(uint64_t address, uint64_t size) { return address && size && shader_can_read(address, size); }

/* ---- Memory ---- */
DkMemBlock Block(uint32_t size, uint32_t flags) {
    DkMemBlockMaker maker;
    dkMemBlockMakerDefaults(&maker, device, (size + DK_MEMBLOCK_ALIGNMENT - 1) & ~(DK_MEMBLOCK_ALIGNMENT - 1));
    maker.flags = flags;
    return dkMemBlockCreate(&maker);
}
constexpr uint32_t Shared = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;

/* Images live in large blocks; the larger ones alone. The same for what is computed and for what is drawn on, in other
 * blocks: surfaces are compressed by the video card, and their memory never becomes a texture, that is not. What is kept
 * for the video card is written by the processor. */
enum class Use { Textures, Surfaces, Computed, Kept };
struct Chunk {
    DkMemBlock block;
    uint32_t size;
    std::map<uint32_t, uint32_t> free; // where: how many bytes
    Use use;
};
std::vector<std::unique_ptr<Chunk>> chunks;
struct Place { Chunk* chunk = nullptr; uint32_t at = 0, size = 0; };
Place Take(uint32_t size, uint32_t alignment, Use use) {
    size = (size + 0xfff) & ~0xfffu;
    const auto from = [&](Chunk& chunk) -> Place {
        for (auto it = chunk.free.begin(); it != chunk.free.end(); ++it) {
            const uint32_t start = it->first, bytes = it->second, at = (start + alignment - 1) & ~(alignment - 1);
            if (at - start + size > bytes) continue;
            chunk.free.erase(it);
            if (at != start) chunk.free[start] = at - start;
            if (at + size != start + bytes) chunk.free[at + size] = start + bytes - at - size;
            return {&chunk, at, size};
        }
        return {};
    };
    for (auto& chunk : chunks) if (chunk->use == use) if (const Place place = from(*chunk); place.chunk) return place;
    const uint32_t bytes = std::max(size, ImageBlock);
    const DkMemBlock block = Block(bytes, use == Use::Kept ? Shared : DkMemBlockFlags_GpuCached | (use != Use::Computed ? DkMemBlockFlags_Image : 0));
    if (!block) return {};
    stats.image_bytes += bytes;
    chunks.push_back(std::make_unique<Chunk>(Chunk{block, bytes, {{0u, bytes}}, use}));
    return from(*chunks.back());
}
void Give(const Place& place) {
    if (!place.chunk) return;
    auto& free = place.chunk->free;
    auto it = free.emplace(place.at, place.size).first;
    if (const auto next = std::next(it); next != free.end() && it->first + it->second == next->first) { it->second += next->second; free.erase(next); }
    if (it != free.begin())
        if (const auto before = std::prev(it); before->first + before->second == it->first) { before->second += it->second; free.erase(it); }
}

std::vector<uint32_t> free_descriptors;

uint64_t marked;
uint64_t Now() {
    uint64_t now;
    asm volatile("mrs %0, cntpct_el0" : "=r"(now)); // libnx's armGetSystemTick: its header does not go with the one of the shaders
    return now;
}
void Spent(int part) { // since the last time
    const uint64_t now = Now();
    if (marked) stats.time[part] += now - marked;
    marked = now;
}

int tiles; // how what is asked now is drawn: 0 without tiles, or which of Sides
void Barrier(DkBarrier mode, uint32_t invalidate) { // the video card waits for what came before
    if (tiles && mode != DkBarrier_None) dkCmdBufTiledCacheOp(cmd, DkTiledCacheOp_Flush);
    if (mode == DkBarrier_Full) ++stats.full_barriers;
    else if (mode != DkBarrier_None) ++stats.barriers;
    dkCmdBufBarrier(cmd, mode, invalidate);
}

/* ---- Frames: two, each one with its commands and its ring ---- */
struct Slot {
    DkMemBlock commands, ring;
    DkFence fence;
    bool used = false;
    std::vector<Place> dead;         // images and descriptors that the commands may still be using
    std::vector<uint32_t> dead_descriptors;
    std::vector<DkMemBlock> extra;   // for what did not fit
    struct Back { uint64_t address; uint32_t width, height, bytes; AmdGpu::TileMode mode; const uint8_t* from; };
    std::vector<Back> backs;         // surfaces that go to the program's memory when all is drawn
    DkMemBlock clocks;               // of the video card, 16 bytes each: the time is in the last 8
    std::vector<uint8_t> kinds;      // what was done before each clock
    uint8_t ways[VIDEO_KINDS] = {}; // of each kind of work, as `tiles`
    DkMemBlock weights;              // a clock and the counter of pixels after each draw, in some frames
    std::vector<VideoHeavy> weighed; // and which draw that was. Without a shader: something else
    uint8_t near = 0;                // how the computations read the memory
    const float* changed = nullptr;  // for the video card to write: how different the two frames are that it had to make one between
    bool weighing = false, apart = false; // apart: the last thing was not a draw
    uint64_t draws = 0;
};
constexpr uint32_t Clocks = 1020;    // then the counters of pixels and corners, at the start and at the end; then the pixels at each clock
Slot slots[Slots];
uint32_t slot, ring_used;
uint64_t frame = 1;
int segment = VIDEO_COPY;
uint64_t bound_now; // which surfaces the draws are being made on, or 0
/* Drawing in tiles: the video card keeps what was asked for a while, and does it by pieces of the surface that fit in its
 * cache. deko3d leaves that off, and what is faster, also the size of the pieces, depends on the work. So, in the frames with
 * many draws, each kind of drawing is made in all the ways, in turns, and from then on in the one that took less. */
int tiles_asked = -1; // by video_tiles
constexpr uint16_t Sides[VIDEO_WAYS] = VIDEO_SIDES;
constexpr int Drawn = VIDEO_SMALL + 1, ManyDraws = 300;
Video::Trial<VIDEO_WAYS> trials[Drawn];
/* How the computations read the memory: past the cache that is near to them, or through it. Chosen in the same way */
int near_asked = -1; // by video_near
Video::Trial<2> nears;
void Tiled(int way) {
    if (way == tiles) return;
    if (tiles) dkCmdBufTiledCacheOp(cmd, DkTiledCacheOp_Flush);
    if (way) dkCmdBufSetTileSize(cmd, Sides[way], Sides[way]);
    dkCmdBufTiledCacheOp(cmd, way ? DkTiledCacheOp_Enable : DkTiledCacheOp_Disable);
    tiles = way;
}
void Clock(int kind) { // the work since the last one was of this kind
    Slot& s = slots[slot];
    if (!s.clocks || s.kinds.size() >= Clocks) return;
    dkCmdBufReportCounter(cmd, DkCounter_Timestamp, dkMemBlockGetGpuAddr(s.clocks) + 16 * s.kinds.size());
    dkCmdBufReportCounter(cmd, DkCounter_FragmentShaderInvocations, dkMemBlockGetGpuAddr(s.clocks) + 16 * (Clocks + 4 + s.kinds.size()));
    s.kinds.push_back(uint8_t(kind));
}
/* The video card starts with a frame before all of it is asked, when it has little else to do. What is asked goes to it in
 * pieces, and each one writes its mark at the end. */
constexpr uint32_t Marks = 256, LeastPiece = 64, MostFaults = 24; // LeastPiece: draws
DkMemBlock mark_memory;
uint64_t sent, finished; // pieces
uint32_t asked;          // draws since the last piece
int pieces_asked = -1;   // by video_pieces
/* When the video card stops (video/fault.h), who draws starts it again and goes on. In the frames after that, each draw goes
 * alone and is waited for: if it stops again, it is known which one did it, and that one is not made any more. */
Video::Trail trail;
int careful;                 // how many frames more
std::set<uint64_t> avoided;  // Video::Asked::what
bool Broken() { return dkQueueIsInErrorState(queue); }
void Recover(bool one);      // one: only the last draw was being done
uint64_t volatile& Mark(uint64_t piece) { return static_cast<uint64_t*>(dkMemBlockGetCpuAddr(mark_memory))[2 * (piece % Marks) + 1]; }
bool Send(DkFence* fence = nullptr) { // false: the video card had stopped, and what was asked is lost
    if (Broken() && stats.faults < MostFaults) { Recover(false); return false; }
    Mark(sent) = 0;
    dkCmdBufReportCounter(cmd, DkCounter_Timestamp, dkMemBlockGetGpuAddr(mark_memory) + 16 * (sent % Marks));
    if (fence) dkCmdBufSignalFence(cmd, fence, true);
    dkQueueSubmitCommands(queue, dkCmdBufFinishList(cmd));
    dkQueueFlush(queue);
    ++sent;
    asked = 0;
    return true;
}
/* The processor wrote for the video card since it began: it may have a part of that from before */
void Afresh() { Barrier(DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_Shader | DkInvalidateFlags_Descriptors | DkInvalidateFlags_L2Cache); }
void Between() { // two draws
    ++asked;
    if (!careful) {
        if (!pieces_asked || (pieces_asked < 0 && (asked < LeastPiece || asked % 8))) return;
        while (finished < sent && Mark(finished)) ++finished;
        if (pieces_asked < 0 && sent - finished > 1) return; // it has enough
    }
    const int was = tiles;
    Tiled(0);
    Clock(segment);
    if (Send() && careful) {
        dkQueueWaitIdle(queue);
        if (Broken()) Recover(true);
        finished = sent;
    }
    Afresh();
    Clock(VIDEO_IDLE);
    Tiled(was);
    slots[slot].apart = true;
    ++stats.pieces;
    Spent(VIDEO_SUBMIT);
}
void Doing(int kind) {
    if (kind == segment) return;
    Tiled(0); // its end is still of the one before
    Clock(segment);
    segment = kind;
    Tiled(slots[slot].ways[kind]);
}
/* Which shaders take the time of the video card */
constexpr uint32_t WeighEvery = 32, MostWeighed = 2000, WeighFrames = 8;
void Weigh(const VideoHeavy& what) {
    Slot& s = slots[slot];
    if (!s.weighing || s.weighed.size() >= MostWeighed) return;
    const DkGpuAddr at = dkMemBlockGetGpuAddr(s.weights) + 32 * s.weighed.size();
    dkCmdBufReportCounter(cmd, DkCounter_Timestamp, at);
    dkCmdBufReportCounter(cmd, DkCounter_FragmentShaderInvocations, at + 16);
    s.weighed.push_back(what);
    s.apart = !what.shader;
}
std::map<std::pair<uint64_t, uint32_t>, VideoHeavy> weights;
uint32_t weighed_frames;
void Weighed(const Slot& s) { // after the video card is done with it
    const uint64_t* c = static_cast<const uint64_t*>(dkMemBlockGetCpuAddr(s.weights));
    uint64_t before[2] = {};
    for (size_t i = 0; i < s.weighed.size(); ++i) {
        const VideoHeavy& what = s.weighed[i];
        const uint64_t now[2] = {c[4 * i + 1], c[4 * i + 2]};
        if (what.shader) {
            auto [it, is_new] = weights.try_emplace({what.shader, uint32_t(what.kind) << 16 | uint32_t(what.how) << 8 | what.compare}, what);
            VideoHeavy& all = it->second;
            if (is_new) all.ms = all.pixels = all.draws = all.corners = 0;
            all.ms += float(double(dkTimestampToNs(now[0] - before[0])) / 1e6);
            all.pixels += float(double(now[1] - before[1]) / 1e6);
            all.draws += 1;
            all.corners += what.corners;
        }
        memcpy(before, now, sizeof now);
    }
    if (++weighed_frames < WeighFrames) return;
    std::vector<VideoHeavy> order;
    for (const auto& [key, all] : weights) order.push_back(all);
    std::sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.ms > b.ms; });
    order.resize(VIDEO_HEAVIEST);
    for (int i = 0; i < VIDEO_HEAVIEST; ++i) {
        VideoHeavy& to = stats.heaviest[i] = order[i];
        for (float* number : {&to.ms, &to.pixels, &to.draws, &to.corners}) *number /= float(weighed_frames);
    }
    ++stats.heavy_turn;
    weights.clear();
    weighed_frames = 0;
}
void Counters(const Slot& s, uint32_t at) {
    if (!s.clocks) return;
    dkCmdBufReportCounter(cmd, DkCounter_FragmentShaderInvocations, dkMemBlockGetGpuAddr(s.clocks) + 16 * (Clocks + at));
    dkCmdBufReportCounter(cmd, DkCounter_VertexShaderInvocations, dkMemBlockGetGpuAddr(s.clocks) + 16 * (Clocks + at + 1));
}
uint64_t last_clock; // of the frame before
void Measured(Slot& s) { // after the video card is done with it
    if (!s.clocks || s.kinds.size() < 2) return;
    const uint64_t* c = static_cast<const uint64_t*>(dkMemBlockGetCpuAddr(s.clocks));
    uint64_t took[VIDEO_KINDS] = {};
    const uint64_t* pixels = c + 2 * (Clocks + 4);
    if (last_clock && c[1] > last_clock) took[VIDEO_IDLE] = dkTimestampToNs(c[1] - last_clock);
    last_clock = c[2 * s.kinds.size() - 1];
    for (size_t i = 1; i < s.kinds.size(); ++i) {
        took[s.kinds[i]] += dkTimestampToNs(c[2 * i + 1] - c[2 * i - 1]);
        stats.shaded[s.kinds[i]] += pixels[2 * i] - pixels[2 * i - 2];
    }
    for (int kind = 0; kind < VIDEO_KINDS; ++kind) stats.card[kind] += took[kind];
    if (!s.weighing && s.draws >= ManyDraws && near_asked < 0) {
        nears.Took(s.near, took[VIDEO_COMPUTE]);
        memcpy(stats.near_time, nears.time, sizeof nears.time);
        memcpy(stats.near_frames, nears.frames, sizeof nears.frames);
    }
    if (s.weighing) Weighed(s);
    else if (s.draws >= ManyDraws && tiles_asked < 0)
        for (int kind = 0; kind < Drawn; ++kind) {
            trials[kind].Took(s.ways[kind], took[kind]);
            memcpy(stats.trial_time[kind], trials[kind].time, sizeof trials[kind].time);
            memcpy(stats.trial_frames[kind], trials[kind].frames, sizeof trials[kind].frames);
        }
    stats.fragments += c[2 * (Clocks + 2)] - c[2 * Clocks];
    stats.vertices += c[2 * (Clocks + 3)] - c[2 * (Clocks + 1)];
    ++stats.card_frames;
}
struct Held { DkGpuAddr at; uint64_t plain = 0; }; // plain: when it was seen that nothing computed is in there (outputs_change)
Video::Once<Held> shared; // what this frame has in the ring already
uint64_t outputs_change = 1; // one more when there is a new place with computed things
/* Now and then, in two frames in a row: how much of what is copied was the same, in the same place? */
constexpr uint64_t CompareEvery = 64;
std::unordered_map<uint64_t, uint64_t> seen;
Video::Once<uint32_t> highest; // of the indices that this frame looked at already
Video::Once<uint32_t> pictures;   // the descriptors of the textures of this frame, by `look` of BindTextures. No surface is there
/* The program's memory is taken as the same until this changes. What was looked at once is not looked at again */
uint64_t look_again = 1;
void Old() { // something may have been written there
    shared.Forget();
    highest.Forget();
    ++look_again;
}

void GiveBack(const Slot::Back& back);
void BindTables() { // of the descriptors
    dkCmdBufBindImageDescriptorSet(cmd, dkMemBlockGetGpuAddr(table_memory), Descriptors);
    dkCmdBufBindSamplerDescriptorSet(cmd, dkMemBlockGetGpuAddr(table_memory) + Descriptors * sizeof(DkImageDescriptor), Samplers);
}
void Fresh() { // the commands of this frame, from nothing
    Slot& s = slots[slot];
    ring_used = 0;
    Old();
    pictures.Forget();
    commands_clear(cmd);
    dkCmdBufAddMemory(cmd, s.commands, 0, CommandBytes);
    Afresh();
    asked = 0;
    BindTables();
    segment = VIDEO_COPY;
    bound_now = 0;
    tiles = 0;
    dkCmdBufTiledCacheOp(cmd, DkTiledCacheOp_Disable);
}
void Begin() {
    Slot& s = slots[slot];
    Spent(VIDEO_SUBMIT);
    if (s.used) while (dkFenceWait(&s.fence, 10'000'000'000) == DkResult_Timeout) Say("a placa de vídeo está há 10 s no mesmo quadro");
    Spent(VIDEO_WAIT);
    if (s.used) Measured(s);
    if (s.used && s.changed) stats.between_cuts += *s.changed > Video::FilterCut;
    s.changed = nullptr;
    s.kinds.clear();
    s.weighed.clear();
    s.weighing = s.weights && tiles_asked <= 0 && frame % WeighEvery == 5;
    s.apart = true;
    for (const auto& back : s.backs) GiveBack(back);
    s.backs.clear();
    s.used = false;
    for (const Place& place : s.dead) Give(place);
    for (const uint32_t id : s.dead_descriptors) if (id) free_descriptors.push_back(id); // 0 is the white one, for who had no place
    for (DkMemBlock block : s.extra) dkMemBlockDestroy(block);
    s.dead.clear();
    s.dead_descriptors.clear();
    s.extra.clear();
    Fresh();
    for (int kind = 0; kind < Drawn; ++kind) {
        const int way = tiles_asked >= 0 ? tiles_asked : trials[kind].Way(frame);
        stats.tiled[kind] = trials[kind].best < 0 && tiles_asked < 0 ? -1 : Sides[way];
        s.ways[kind] = s.weighing ? 0 : uint8_t(way); // to weigh, one draw at a time
    }
    s.near = near_asked >= 0 ? uint8_t(near_asked) : uint8_t(nears.Way(frame));
    stats.nearer = near_asked < 0 && nears.best < 0 ? -1 : s.near;
    if (frame % CompareEvery == 2) seen.clear();
    s.draws = stats.draws;
    Clock(segment);
    Counters(s, 0);
}
void End() {
    Slot& s = slots[slot];
    Tiled(0);
    Clock(segment);
    Counters(s, 2);
    s.draws = stats.draws - s.draws;
    s.used = Send(&s.fence);
    slot = (slot + 1) % Slots;
}
DkMemBlock Extra(uint32_t size) {
    const DkMemBlock block = Block(size, Shared);
    if (block) slots[slot].extra.push_back(block);
    ++stats.full_rings;
    return block;
}
void MoreCommands(void*, DkCmdBuf buffer, size_t least) {
    const uint32_t size = uint32_t(std::max<size_t>(least, 1 << 20) + DK_MEMBLOCK_ALIGNMENT - 1) & ~(DK_MEMBLOCK_ALIGNMENT - 1);
    if (const DkMemBlock block = Extra(size)) dkCmdBufAddMemory(buffer, block, 0, size);
}
constexpr uint32_t Nothing = 2048, NothingWritten = 3072; // in constant_memory: zeros for who found no memory, as an address of 0 stops the video card
/* Room for the video card to read, until this frame is done */
struct Room { DkGpuAddr gpu; void* cpu; };
Room Reserve(uint32_t size) {
    stats.copied += size;
    DkMemBlock block = slots[slot].ring;
    uint32_t at = ring_used;
    if (at + size + 256 <= RingBytes) ring_used = (at + size + 255) & ~255u;
    else { at = 0; block = Extra(size); }
    if (!block) return {};
    return {dkMemBlockGetGpuAddr(block) + at, static_cast<uint8_t*>(dkMemBlockGetCpuAddr(block)) + at};
}
DkGpuAddr Push(const void* data, uint32_t size) {
    const Room room = Reserve(size);
    if (room.cpu) {
        memcpy(room.cpu, data, size);
        memset(static_cast<uint8_t*>(room.cpu) + size, 0, -size & 255); // a uniform block ends at a multiple of 256, and what is past the end is 0
    }
    return room.gpu;
}
uint64_t Sample(uint64_t address, uint64_t span, uint32_t points);
/* What has been the same for a while in the program's memory has a copy that stays */
Video::Looks looks;
struct Same {
    Video::Steady steady;
    Video::Looks::Ticket ticket; // for the next frame
    Place place;
    uint64_t used = 0;
    uint32_t highest = 0, highest_of = 0; // of the indices; highest_of: which kind of them, or 0 if nobody looked
};
std::unordered_map<uint64_t, Same> kept;
constexpr uint32_t LeastKept = 1024;
constexpr uint64_t MostKept = 96 << 20;
void Release(Same& k) {
    if (!k.place.chunk) return;
    stats.kept_bytes -= k.place.size;
    slots[slot].dead.push_back(std::exchange(k.place, {}));
    k.highest_of = 0;
}
DkGpuAddr Keep(uint64_t key, uint64_t address, uint32_t size) { // 0: it has to be copied
    Same& k = kept[key];
    k.used = frame;
    const auto* const from = reinterpret_cast<const uint8_t*>(uintptr_t(address));
    Video::Parts parts;
    looks.Get(k.ticket, &parts);
    const bool same = k.steady.Look(from, size, frame, parts);
    const Video::Parts next = k.steady.Next(size, frame + 1);
    k.ticket = looks.AskParts(from, size, next.first, next.count);
    if (!same) {
        stats.kept_changed += k.place.chunk != nullptr;
        Release(k);
        return 0;
    }
    if (!k.place.chunk) {
        if (stats.kept_bytes >= MostKept) return 0;
        k.place = Take(size, 256, Use::Kept);
        if (!k.place.chunk) return 0;
        stats.kept_bytes += k.place.size;
        uint8_t* const to = static_cast<uint8_t*>(dkMemBlockGetCpuAddr(k.place.chunk->block)) + k.place.at;
        memcpy(to, from, size);
        memset(to + size, 0, -size & 255); // as in Push
    }
    stats.kept_used += size;
    return dkMemBlockGetGpuAddr(k.place.chunk->block) + k.place.at;
}
DkGpuAddr PushShared(uint64_t address, uint32_t size) {
    const uint64_t key = Mix(Mix(0, address), size);
    if (const Held* const found = shared.Find(key)) return found->at;
    video_reads(address, size);
    if (size >= LeastKept) if (const DkGpuAddr at = Keep(key, address, size)) return shared.Add(key, {at}).at;
    const DkGpuAddr at = Push(reinterpret_cast<const void*>(uintptr_t(address)), size);
    if (frame % CompareEvery < 2) {
        const uint64_t sum = Sample(address, size, 64);
        if (frame % CompareEvery) {
            const auto before = seen.find(key);
            stats.compared += size;
            if (before != seen.end() && before->second == sum) stats.repeated += size;
        } else seen[key] = sum;
    }
    return shared.Add(key, {at}).at;
}

/* ---- Descriptors ---- */
uint32_t descriptor_count, sampler_count;
std::unordered_map<uint64_t, uint32_t> samplers;
struct { uint64_t key; uint32_t id; } last_samplers[64]; // a few of them, quicker to find
uint32_t Describe(const DkImageView& view) {
    uint32_t id = descriptor_count;
    if (!free_descriptors.empty()) { id = free_descriptors.back(); free_descriptors.pop_back(); }
    else if (descriptor_count == Descriptors) return 0;
    else ++descriptor_count;
    dkImageDescriptorInitialize(static_cast<DkImageDescriptor*>(dkMemBlockGetCpuAddr(table_memory)) + id, &view, false, false);
    Barrier(DkBarrier_None, DkInvalidateFlags_Descriptors);
    return id;
}
uint32_t anisotropy_asked = 1; // by video_anisotropy
uint32_t SamplerFor(const AmdGpu::Sampler& s, bool shadow) {
    auto& made = samplers;
    const auto smooth = [](AmdGpu::Filter f) { return f == AmdGpu::Filter::Bilinear || f == AmdGpu::Filter::AnisoLinear ? DkFilter_Linear : DkFilter_Nearest; };
    /* What the program asks, or more in what it smooths and that has smaller versions: the ground and the walls, not the menus */
    uint32_t most = s.xy_min_filter == AmdGpu::Filter::AnisoLinear ? 1u << std::min(uint32_t(s.max_aniso.Value()), 4u) : 1;
    if (!shadow && smooth(s.xy_min_filter) == DkFilter_Linear && smooth(s.xy_mag_filter) == DkFilter_Linear && s.mip_filter != AmdGpu::MipFilter::None && s.MaxLod() > 0) most = std::max(most, anisotropy_asked);
    const uint64_t key = Mix(Mix(Mix(0, s.raw0), s.raw1), uint64_t(most) << 1 | shadow);
    auto& last = last_samplers[(key ^ key >> 32) % std::size(last_samplers)];
    if (last.key == key && key) return last.id;
    if (const auto found = made.find(key); found != made.end()) {
        last = {key, found->second};
        return found->second;
    }
    if (sampler_count == Samplers) return 0;
    const auto wrap = [](AmdGpu::ClampMode m) {
        switch (m) {
        case AmdGpu::ClampMode::Wrap: return DkWrapMode_Repeat;
        case AmdGpu::ClampMode::Mirror: return DkWrapMode_MirroredRepeat;
        case AmdGpu::ClampMode::ClampBorder:
        case AmdGpu::ClampMode::ClampHalfBorder: return DkWrapMode_ClampToBorder;
        default: return DkWrapMode_ClampToEdge;
        }
    };
    DkSampler d;
    dkSamplerDefaults(&d);
    d.wrapMode[0] = wrap(s.clamp_x);
    d.wrapMode[1] = wrap(s.clamp_y);
    d.wrapMode[2] = wrap(s.clamp_z);
    d.magFilter = smooth(s.xy_mag_filter);
    d.minFilter = smooth(s.xy_min_filter);
    d.mipFilter = s.mip_filter == AmdGpu::MipFilter::Point ? DkMipFilter_Nearest : s.mip_filter == AmdGpu::MipFilter::Linear ? DkMipFilter_Linear : DkMipFilter_None;
    d.maxAnisotropy = float(most);
    d.compareEnable = shadow;
    d.compareOp = DkCompareOp(1 + int(s.depth_compare_func.Value()));
    d.lodClampMin = s.MinLod();
    d.lodClampMax = std::max(s.MaxLod(), d.lodClampMin);
    d.lodBias = std::clamp(s.LodBias(), -15.99f, 15.99f);
    if (s.border_color_type == AmdGpu::BorderColor::White) for (auto& c : d.borderColor) c.value_f = 1.f;
    else if (s.border_color_type == AmdGpu::BorderColor::OpaqueBlack) d.borderColor[3].value_f = 1.f;
    const uint32_t id = sampler_count++;
    uint8_t* table = static_cast<uint8_t*>(dkMemBlockGetCpuAddr(table_memory)) + Descriptors * sizeof(DkImageDescriptor);
    dkSamplerDescriptorInitialize(reinterpret_cast<DkSamplerDescriptor*>(table) + id, &d);
    Barrier(DkBarrier_None, DkInvalidateFlags_Descriptors);
    return made[key] = id;
}
DkImageSwizzle Swizzle(AmdGpu::CompSwizzle c) {
    switch (c) {
    case AmdGpu::CompSwizzle::Zero: return DkImageSwizzle_Zero;
    case AmdGpu::CompSwizzle::One: return DkImageSwizzle_One;
    case AmdGpu::CompSwizzle::Green: return DkImageSwizzle_Green;
    case AmdGpu::CompSwizzle::Blue: return DkImageSwizzle_Blue;
    case AmdGpu::CompSwizzle::Alpha: return DkImageSwizzle_Alpha;
    default: return DkImageSwizzle_Red;
    }
}
/* ---- What the program asks in one frame, to find out where an image is lost ---- */
constexpr size_t FirstLines = 12, LastLines = 36;
bool tracing;
std::string traced;             // of the draw that is being made
std::vector<std::string> trace; // the first draws, and the last ones in a circle
size_t trace_count;
void Trace(const char* format, ...) __attribute__((format(printf, 1, 2)));
void Trace(const char* format, ...) {
    if (!tracing) return;
    char text[200];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(text, sizeof text, format, arguments);
    va_end(arguments);
    traced += text;
}
std::string whole; // the file for every draw, if there is one
#define Trace(...) (tracing ? Trace(__VA_ARGS__) : void()) // so that what it would tell is not even looked for
void TraceEnd() {
    if (!tracing) return;
    const size_t at = !whole.empty() ? trace_count : trace_count < FirstLines ? trace_count : FirstLines + (trace_count - FirstLines) % LastLines;
    if (at >= trace.size()) trace.resize(at + 1);
    trace[at] = std::to_string(++trace_count) + ":" + traced;
    traced.clear();
}

/* The names of the instructions of a pixel shader, and how many of each: once in each photo */
std::set<uint64_t> told_programs;
void TellInstructions(const Regs& regs) {
    const uint64_t at = uint64_t(uintptr_t(regs.ps_program.Address<const uint32_t*>()));
    if (!told_programs.insert(at).second) { Trace(" | instruções: as de %#llx", (unsigned long long)at); return; }
    const auto params = AmdGpu::GetParams(regs.ps_program);
    std::map<std::string_view, uint32_t> count;
    std::vector<Shader::Gcn::GcnInst> all;
    try {
        Shader::Gcn::GcnCodeSlice slice(params.code.data(), params.code.data() + params.code.size());
        Shader::Gcn::GcnDecodeContext decoder;
        while (!slice.atEnd()) all.push_back(decoder.decodeInstruction(slice));
    } catch (...) { Trace(" | instruções de %#llx: não li", (unsigned long long)at); return; }
    for (const auto& inst : all) ++count[magic_enum::enum_name(inst.opcode)];
    std::string list;
    for (const auto& [name, n] : count) { list += ' '; list += name; list += ' '; list += std::to_string(n); }
    // The operands of the instructions of 64 bit floats, and the names of the two before and after
    for (size_t i = 0; i < all.size(); ++i) {
        if (all[i].inst_class != Shader::Gcn::InstClass::VectorFpArith64) continue;
        list += " | "; list += magic_enum::enum_name(all[i].opcode); list += " em "; list += std::to_string(i);
        const auto operand = [&](const char* what, const Shader::Gcn::InstOperand& o) {
            char text[160];
            snprintf(text, sizeof text, " %s %u %u%s%s%s%s", what, unsigned(o.field), o.code,
                     o.input_modifier.abs ? " abs" : "", o.input_modifier.neg ? " neg" : "", o.output_modifier.clamp ? " clamp" : "",
                     o.output_modifier.multiplier != 0.f ? " vezes" : "");
            list += text;
        };
        for (uint32_t k = 0; k < all[i].src_count && k < 3; ++k) operand("de", all[i].src[k]);
        operand("para", all[i].dst[0]);
        list += " (perto:";
        for (size_t k = i < 2 ? 0 : i - 2; k < all.size() && k <= i + 2; ++k)
            if (k != i) { list += ' '; list += magic_enum::enum_name(all[k].opcode); }
        list += ')';
    }
    Trace(" | instruções de %#llx:", (unsigned long long)at);
    for (size_t i = 0; i < list.size(); i += 150) Trace("%s", list.substr(i, 150).c_str());
}

/* Who reads what was drawn waits for it; only once for each group of draws */
uint64_t serial = 1, waited;
void WaitDraws(uint64_t last) {
    if (last <= waited) return;
    Barrier(DkBarrier_Fragments, DkInvalidateFlags_Image);
    waited = serial - 1; // the draw that asks comes after it
}
void SetSwizzle(DkImageView& view, const AmdGpu::CompMapping& m) {
    view.swizzle[0] = Swizzle(m.r);
    view.swizzle[1] = Swizzle(m.g);
    view.swizzle[2] = Swizzle(m.b);
    view.swizzle[3] = Swizzle(m.a);
}

/* ---- Formats ---- */
DkImageFormat FormatOf(AmdGpu::DataFormat d, AmdGpu::NumberFormat n) { // DkImageFormat_None: unknown
    using DF = AmdGpu::DataFormat;
    using NF = AmdGpu::NumberFormat;
    const bool real = n == NF::Float, linear = n != NF::Srgb, sign = n == NF::Snorm, whole = n == NF::Uint;
    switch (d) {
    case DF::Format8: return whole ? DkImageFormat_R8_Uint : sign ? DkImageFormat_R8_Snorm : DkImageFormat_R8_Unorm;
    case DF::Format8_8: return whole ? DkImageFormat_RG8_Uint : sign ? DkImageFormat_RG8_Snorm : DkImageFormat_RG8_Unorm;
    case DF::Format8_8_8_8:
        return !linear ? DkImageFormat_RGBA8_Unorm_sRGB : whole ? DkImageFormat_RGBA8_Uint : sign ? DkImageFormat_RGBA8_Snorm : DkImageFormat_RGBA8_Unorm;
    case DF::Format16: return real ? DkImageFormat_R16_Float : whole ? DkImageFormat_R16_Uint : DkImageFormat_R16_Unorm;
    case DF::Format16_16: return real ? DkImageFormat_RG16_Float : whole ? DkImageFormat_RG16_Uint : DkImageFormat_RG16_Unorm;
    case DF::Format16_16_16_16: return real ? DkImageFormat_RGBA16_Float : whole ? DkImageFormat_RGBA16_Uint : DkImageFormat_RGBA16_Unorm;
    case DF::Format32: return whole ? DkImageFormat_R32_Uint : DkImageFormat_R32_Float;
    case DF::Format32_32: return DkImageFormat_RG32_Float;
    case DF::Format32_32_32_32: return DkImageFormat_RGBA32_Float;
    case DF::Format2_10_10_10: return DkImageFormat_RGB10A2_Unorm;
    case DF::Format10_11_11:
    case DF::Format11_11_10: return DkImageFormat_RG11B10_Float;
    case DF::FormatBc1: return linear ? DkImageFormat_RGBA_BC1 : DkImageFormat_RGBA_BC1_sRGB;
    case DF::FormatBc2: return linear ? DkImageFormat_RGBA_BC2 : DkImageFormat_RGBA_BC2_sRGB;
    case DF::FormatBc3: return linear ? DkImageFormat_RGBA_BC3 : DkImageFormat_RGBA_BC3_sRGB;
    case DF::FormatBc4: return sign ? DkImageFormat_R_BC4_Snorm : DkImageFormat_R_BC4_Unorm;
    case DF::FormatBc5: return sign ? DkImageFormat_RG_BC5_Snorm : DkImageFormat_RG_BC5_Unorm;
    case DF::FormatBc7: return linear ? DkImageFormat_RGBA_BC7_Unorm : DkImageFormat_RGBA_BC7_Unorm_sRGB;
    default: return DkImageFormat_None;
    }
}
DkImageFormat Degammed(DkImageFormat f) { // the same bits, read as sRGB: what Video::CardDegammas says there is
    switch (f) {
    case DkImageFormat_RGBA8_Unorm: return DkImageFormat_RGBA8_Unorm_sRGB;
    case DkImageFormat_BGRA8_Unorm: return DkImageFormat_BGRA8_Unorm_sRGB;
    case DkImageFormat_RGBA_BC1: return DkImageFormat_RGBA_BC1_sRGB;
    case DkImageFormat_RGBA_BC2: return DkImageFormat_RGBA_BC2_sRGB;
    case DkImageFormat_RGBA_BC3: return DkImageFormat_RGBA_BC3_sRGB;
    case DkImageFormat_RGBA_BC7_Unorm: return DkImageFormat_RGBA_BC7_Unorm_sRGB;
    default: return f;
    }
}
bool MakeImage(DkImage& image, Place& place, DkImageType type, DkImageFormat format, uint32_t w, uint32_t h, uint32_t d, uint32_t levels, uint32_t flags) {
    DkImageLayoutMaker maker;
    DkImageLayout layout;
    dkImageLayoutMakerDefaults(&maker, device);
    maker.type = type;
    maker.flags = flags;
    maker.format = format;
    maker.dimensions[0] = w;
    maker.dimensions[1] = h;
    maker.dimensions[2] = d;
    maker.mipLevels = levels;
    const bool block = format >= DkImageFormat_RGB_BC1 && format <= DkImageFormat_RGBA_BC7_Unorm_sRGB;
    if (type != DkImageType_3D && (block ? (h + 3) / 4 : h) <= 8) { // deko3d picks two blocks of 8 rows for 6 to 8 rows, and the card reads one
        maker.flags |= DkImageFlags_CustomTileSize;
        maker.tileSize = DkTileSize_OneGob;
    }
    dkImageLayoutInitialize(&layout, &maker);
    place = Take(uint32_t(dkImageLayoutGetSize(&layout)), dkImageLayoutGetAlignment(&layout), flags & DkImageFlags_HwCompression ? Use::Surfaces : Use::Textures);
    if (!place.chunk) return false;
    dkImageInitialize(&image, &layout, place.chunk->block, place.at);
    return true;
}

/* For what is drawn on. With the compression of the video card, 24 layers of depth on 4096x4096 took 37 ms instead of 181 */
constexpr uint32_t SurfaceFlags = DkImageFlags_UsageRender | DkImageFlags_Usage2DEngine | DkImageFlags_HwCompression;

/* Enough to notice that the program wrote something else in the same place: a few of the words */
uint64_t Sample(uint64_t address, uint64_t span, uint32_t points) {
    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(uintptr_t(address));
    const uint64_t step = std::max<uint64_t>(8, span / points & ~7ull);
    uint64_t hash = span, word;
    for (uint64_t i = 0; i + 8 <= span; i += step) { memcpy(&word, bytes + i, 8); hash = Mix(hash, word); }
    return hash;
}
constexpr uint32_t Few = 64;

/* ---- What was computed ---- */
/* It is not in the program's memory, where the video card of the PS4 writes it: the program's processor does not see it */
struct Output {
    uint64_t size;
    Place place;
    uint64_t used, batch; // the last frame, and between which waits it was computed
    uint64_t sum;         // of the program's memory then: if that changes, its processor wrote something else there
    uint32_t skew;        // a multiple of 16 there is one here
    uint64_t looked = 0;  // when that was seen to be the same: look_again
    DkGpuAddr At() const { return dkMemBlockGetGpuAddr(place.chunk->block) + place.at + skew; }
};
Video::Outputs<Output> outputs;
uint64_t batch = 1, computed_at; // the draws that there were when something was computed
bool fed;                        // the draw that is being made reads something computed
void WaitComputed() { // and the draws that were reading
    Barrier(DkBarrier_Primitives, DkInvalidateFlags_Image | DkInvalidateFlags_Shader);
    ++batch;
}
uint64_t Beneath(uint64_t address, uint64_t size) { return Readable(address, size) ? Sample(address, size, Few) : 0; }
bool StillThere(Output& o, uint64_t address) { // its place in the program's memory is as it was. A few words of each are slow to get
    if (o.looked == look_again) return true;
    if (Beneath(address, o.size) != o.sum) return false;
    o.looked = look_again;
    return true;
}
void Drop(std::map<uint64_t, Output>::iterator it) {
    slots[slot].dead.push_back(it->second.place);
    outputs.all.erase(it);
}
/* A piece of the program's memory for the video card to read, with what was computed there */
DkGpuAddr Newest(uint64_t address, uint32_t size) {
    if (outputs.all.empty()) return PushShared(address, size);
    const uint64_t plain = Mix(Mix(0, address), size);
    if (const Held* const found = shared.Find(plain); found && found->plain == outputs_change) return found->at;
    const auto good = [](auto it) {
        if (StillThere(it->second, it->first)) return true;
        ++stats.rewritten;
        Drop(it);
        return false;
    };
    if (const auto it = outputs.With(address, size, Slack); it != outputs.all.end()) {
        if (!good(it)) return PushShared(address, size);
        if (it->second.batch == batch) WaitComputed();
        it->second.used = frame;
        fed = true;
        return it->second.At() + (address - it->first);
    }
    bool some = false, wait = false;
    outputs.Over(address, size, [&](auto it) { if (good(it)) some = true, wait |= it->second.batch == batch; });
    if (!some) {
        const DkGpuAddr at = PushShared(address, size);
        if (at) shared.Add(plain, {at, outputs_change});
        return at;
    }
    if (wait) WaitComputed();
    fed = true;
    const uint64_t key = Mix(Mix(Mix(1, address), size), batch);
    if (const Held* const found = shared.Find(key)) return found->at;
    const DkGpuAddr at = Push(reinterpret_cast<const void*>(uintptr_t(address)), size);
    if (!at) return at;
    video_reads(address, size);
    outputs.Over(address, size, [&](auto it) {
        const uint64_t from = std::max(address, it->first), to = std::min(address + size, it->first + it->second.size);
        dkCmdBufCopyBuffer(cmd, it->second.At() + (from - it->first), at + (from - address), uint32_t(to - from));
        it->second.used = frame;
    });
    Barrier(DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_Shader);
    return shared.Add(key, {at}).at;
}
/* Where the video card writes instead of there. What it does not write stays as it was. */
DkGpuAddr Computed(uint64_t address, uint32_t size) {
    auto it = outputs.With(address, size, 0);
    if (it != outputs.all.end() && !StillThere(it->second, it->first)) { ++stats.rewritten; Drop(it); it = outputs.all.end(); }
    if (it != outputs.all.end()) {
        if (it->second.batch == batch) WaitComputed();
    } else {
        const Place place = Take(size + Slack + 16, 256, Use::Computed);
        if (!place.chunk) return 0;
        const DkGpuAddr before = Readable(address, size) ? Newest(address, size) : 0;
        outputs.Over(address, size, Drop);
        it = outputs.all.emplace(address, Output{size, place, frame, 0, Beneath(address, size), uint32_t(address % 16), look_again}).first;
        ++outputs_change;
        if (before) {
            dkCmdBufCopyBuffer(cmd, before, it->second.At(), size);
            Barrier(DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_Shader);
        }
    }
    it->second.used = frame;
    it->second.batch = batch;
    return it->second.At() + (address - it->first);
}

/* ---- What is drawn on ---- */
/* Only formats of the same size, both of integers or neither, may look at the same image */
struct Shape { uint32_t bytes; bool whole; bool operator==(const Shape&) const = default; };
Shape ShapeOf(AmdGpu::DataFormat d, AmdGpu::NumberFormat n) { return {AmdGpu::NumBitsPerBlock(d) / 8, FormatOf(d, n) != DkImageFormat_R32_Float && n == AmdGpu::NumberFormat::Uint}; }
constexpr Shape FourBytes = {4, false};
constexpr uint64_t MostReturned = 1 << 20; // of a surface that goes back to the program's memory
uint32_t scale_asked = Video::Same;   // by video_scale (scale.h)
bool scale_all;                       // not only what is a part of the screen
struct Target {
    DkImage image;
    Place place;
    uint32_t width = 0, height = 0;             // for the program. The image has Wide and High
    uint32_t halves = Video::Same, asked = Video::Same; // how much larger it is, and what was asked when it was made
    uint32_t Wide() const { return Video::Larger(width, halves); }
    uint32_t High() const { return Video::Larger(height, halves); }
    uint32_t whole_width = 0, whole_height = 0; // as the program asked: the image may be smaller (Cut)
    bool keep = false;                          // it has to have all of it
    DkImageFormat format = DkImageFormat_None;
    Shape shape = FourBytes;
    uint64_t draws = 0;
    bool returns = false;               // the program's processor reads it
    uint64_t returned = 0;              // the last draw that went back
    AmdGpu::TileMode mode{};
    uint32_t seen[2] = {};              // two of the pixels that went back, for the photo
    uint64_t last = 0, copied = ~0ull; // the last draw that wrote on it, and the one that the cut has
    uint64_t bytes = 0, sum = 0, checked = 0; // in the program's memory, to notice that something else is there now
    std::unordered_map<uint64_t, uint32_t> descriptors; // by format and order of the colors
    /* Surfaces are larger than what is seen, up to the next tile, and who reads them wants only that */
    std::unique_ptr<Target> cut;
};
std::unordered_map<uint64_t, Target> targets; // by where they are for the program
std::unordered_map<uint64_t, bool> metas;     // the small tables that say what is clear. True: all of it

void Forget(Target& t) {
    if (t.place.chunk) slots[slot].dead.push_back(t.place);
    for (const auto& d : t.descriptors) slots[slot].dead_descriptors.push_back(d.second);
    t.descriptors.clear();
    t.place = {};
    if (t.cut) Forget(*t.cut);
    t.cut.reset();
}
bool IsDepth(DkImageFormat f) { return f == DkImageFormat_ZF32 || f == DkImageFormat_ZF32_X24S8; }
bool HasStencil(const Regs& regs, const Target* depth) { return depth && depth->format == DkImageFormat_ZF32_X24S8 && regs.depth_buffer.StencilValid(); }
DkStencilOp StencilOpOf(AmdGpu::StencilFunc f) { // as shadPS4's LiverpoolToVK::StencilOp
    using SF = AmdGpu::StencilFunc;
    switch (f) {
    case SF::Zero: return DkStencilOp_Zero;
    case SF::Ones: // no such thing here: shadPS4 also replaces
    case SF::ReplaceTest:
    case SF::ReplaceOp: return DkStencilOp_Replace;
    case SF::AddClamp: return DkStencilOp_Incr;
    case SF::SubClamp: return DkStencilOp_Decr;
    case SF::Invert: return DkStencilOp_Invert;
    case SF::AddWrap: return DkStencilOp_IncrWrap;
    case SF::SubWrap: return DkStencilOp_DecrWrap;
    default: return DkStencilOp_Keep; // Keep, and the operations of bits, that have no equal
    }
}
uint32_t HalvesFor(const Target& t, uint32_t width, uint32_t height) { return !t.returns && (scale_all || Video::OfTheScreen(width, height)) ? scale_asked : Video::Same; }
/* Another scale was chosen: what is already drawn goes on in an image with the new size, because not everything is drawn again
 * in each frame. False: this one starts again, which is good for depths and for lights */
void Become(Target& t, Target& other);
bool Resize(Target& t) {
    const uint32_t halves = HalvesFor(t, t.whole_width, t.whole_height);
    if (halves != t.halves) {
        const auto f = t.format;
        if (f != DkImageFormat_RGBA8_Unorm && f != DkImageFormat_RGBA8_Unorm_sRGB && f != DkImageFormat_BGRA8_Unorm && f != DkImageFormat_BGRA8_Unorm_sRGB) return false;
        Target other;
        other.width = t.width;
        other.height = t.height;
        other.halves = halves;
        if (!MakeImage(other.image, other.place, DkImageType_2D, f, other.Wide(), other.High(), 1, 1, SurfaceFlags)) return false;
        DkImageView source, destination;
        dkImageViewDefaults(&source, &t.image);
        dkImageViewDefaults(&destination, &other.image);
        source.format = destination.format = DkImageFormat_RGBA8_Unorm; // as it is in the memory
        const DkImageRect from = {0, 0, 0, t.Wide(), t.High(), 1}, to = {0, 0, 0, other.Wide(), other.High(), 1};
        WaitDraws(t.last);
        Doing(VIDEO_COPY);
        dkCmdBufBlitImage(cmd, &source, &from, &destination, &to, DkBlitFlag_FilterLinear, 0);
        Barrier(DkBarrier_Full, DkInvalidateFlags_Image);
        pictures.Forget();
        if (t.cut) Forget(*t.cut);
        t.cut.reset();
        Become(t, other);
        t.halves = halves;
    }
    t.asked = scale_asked;
    return true;
}
/* depth: what is in front; and a stencil next to it, when the program has one */
Target* TargetFor(uint64_t address, uint32_t width, uint32_t height, DkImageFormat format, Shape shape, bool depth) {
    if (!address || !width || !height || width > 16384 || height > 16384 || format == DkImageFormat_None) return nullptr;
    Target& t = targets[address];
    const bool was_depth = IsDepth(t.format), same = !depth || t.format == format || t.format == DkImageFormat_ZF32_X24S8; // a stencil that is not used does no harm
    if (t.place.chunk && t.whole_width >= width && t.whole_height >= height && was_depth == depth && same && t.shape == shape && (t.asked == scale_asked || Resize(t))) return &t;
    if (t.place.chunk) Forget(t);
    pictures.Forget(); // there may have been a texture in this place
    t.width = t.whole_width = width;
    t.height = t.whole_height = height;
    t.format = format;
    t.shape = shape;
    t.bytes = uint64_t(width) * height * shape.bytes;
    t.returns = !depth && t.bytes <= MostReturned && video_returns(address);
    t.asked = scale_asked;
    t.halves = HalvesFor(t, width, height);
    if (!MakeImage(t.image, t.place, DkImageType_2D, format, t.Wide(), t.High(), 1, 1, SurfaceFlags)) {
        Say("sem memória para uma superfície de %ux%u", t.Wide(), t.High());
        return nullptr;
    }
    ++stats.targets;
    t.returned = 0;
    t.sum = Readable(address, t.bytes) ? Sample(address, t.bytes, Few) : 0;
    DkImageView view; // the program may use it before it clears it
    dkImageViewDefaults(&view, &t.image);
    if (depth) { DkImageView const* none = nullptr; dkCmdBufBindRenderTargets(cmd, &none, 0, &view); }
    else dkCmdBufBindRenderTarget(cmd, &view, nullptr);
    bound_now = 0;
    const DkScissor all = {0, 0, t.Wide(), t.High()};
    dkCmdBufSetScissors(cmd, 0, &all, 1);
    if (depth) dkCmdBufClearDepthStencil(cmd, true, 1.f, 0xff, 0);
    else dkCmdBufClearColorFloat(cmd, 0, DkColorMask_RGBA, 0, 0, 0, 0);
    return &t;
}
/* The same content in another image, which has the smaller of both sizes of it */
bool CopyTo(Target& to, Target& from) {
    if (!to.place.chunk && !MakeImage(to.image, to.place, DkImageType_2D, to.format, to.Wide(), to.High(), 1, 1, SurfaceFlags)) return false;
    DkImageView source, destination;
    dkImageViewDefaults(&source, &from.image);
    dkImageViewDefaults(&destination, &to.image);
    const DkImageRect all = {0, 0, 0, std::min(from.Wide(), to.Wide()), std::min(from.High(), to.High()), 1};
    WaitDraws(from.last);
    Doing(VIDEO_COPY);
    dkCmdBufCopyImage(cmd, &source, &all, &destination, &all, 0);
    Barrier(DkBarrier_Full, DkInvalidateFlags_Image);
    ++stats.cuts;
    return true;
}
void Become(Target& t, Target& other) { // the image of the other one, which ends
    slots[slot].dead.push_back(t.place); // it may still be bound: it lasts until the end of the frame
    for (const auto& d : t.descriptors) slots[slot].dead_descriptors.push_back(d.second);
    t.image = other.image;
    t.place = std::exchange(other.place, {});
    t.width = other.width;
    t.height = other.height;
    t.descriptors = std::exchange(other.descriptors, {});
}
/* The surface with the size that who reads it wants. When what is left over is only what completes the tiles, the surface
 * has that size from then on, and there is nothing to copy the next times. bound: this draw is made on it. */
Target& Cut(Target& t, uint32_t width, uint32_t height, bool bound) {
    const bool smaller = t.width != t.whole_width || t.height != t.whole_height;
    if (smaller && !bound && (width > t.width || height > t.height)) { // someone wants all of it: no more of this
        Target whole;
        whole.width = t.whole_width;
        whole.height = t.whole_height;
        whole.format = t.format;
        whole.halves = t.halves;
        if (CopyTo(whole, t)) Become(t, whole), t.keep = true;
    }
    const bool same = width == t.width && height == t.height;
    if ((same && !(bound && smaller)) || width > t.width || height > t.height) return t;
    if (t.cut && (t.cut->width != width || t.cut->height != height)) { Forget(*t.cut); t.cut.reset(); }
    if (!t.cut) {
        t.cut = std::make_unique<Target>();
        t.cut->width = width;
        t.cut->height = height;
        t.cut->format = t.format;
        t.cut->halves = t.halves;
        t.copied = ~0ull;
    }
    if (t.copied != t.last) {
        if (!CopyTo(*t.cut, t)) { t.cut.reset(); return t; }
        t.copied = t.last;
    }
    if (bound || smaller || t.keep || t.returns || t.width - width >= 128 || t.height - height >= 64) return *t.cut;
    Become(t, *t.cut);
    t.cut.reset();
    return t;
}
/* The program measures how bright the image is in a small surface, and its processor reads it: nothing there means darkness,
 * and the light grows without an end. SpartanPort and OlympusPort, by KaueSantosOFC, found the same in their games. */
void AskBack() { // at the end of a frame
    bool first = true;
    for (auto& [address, t] : targets) {
        if (!t.returns || !t.place.chunk || t.returned == t.last) continue;
        const Room room = Reserve(uint32_t(t.bytes));
        if (!room.cpu) return;
        if (std::exchange(first, false)) Barrier(DkBarrier_Full, DkInvalidateFlags_Image);
        DkImageView view;
        dkImageViewDefaults(&view, &t.image);
        const DkImageRect all = {0, 0, 0, t.width, t.height, 1};
        const DkCopyBuf out = {room.gpu, 0, 0};
        dkCmdBufCopyImageToBuffer(cmd, &view, &all, &out, 0);
        slots[slot].backs.push_back({address, t.width, t.height, t.shape.bytes, t.mode, static_cast<const uint8_t*>(room.cpu)});
        if (!t.returned) Say("superfície devolvida ao jogo: %#llx, %ux%u, organização %u", (unsigned long long)address, t.width, t.height, uint32_t(t.mode));
        t.returned = t.last;
    }
}
void GiveBack(const Slot::Back& back) { // when the video card is done with it
    const auto found = targets.find(back.address);
    if (found == targets.end() || found->second.width != back.width || found->second.height != back.height || !found->second.returns) return;
    Target& t = found->second;
    const std::vector<uint8_t> rows(back.from, back.from + t.bytes); // slow memory: only once
    if (!Video::Store(back.address, back.mode, back.bytes * 8, back.width, back.height, 0, back.width, back.height, rows.data())) return;
    t.sum = Readable(back.address, t.bytes) ? Sample(back.address, t.bytes, Few) : 0; // it is still the same surface
    for (uint32_t i = 0; i < 2 && back.bytes == 4 && back.height > 4; ++i) memcpy(&t.seen[i], &rows[(size_t(i) * 4 * back.width + i * 4) * 4], 4);
    looks.Wrote(back.address, t.bytes);
    ++stats.returned;
}
bool TakeClear(uint64_t address) { // the table is known from now on
    const auto found = metas.find(address);
    if (found == metas.end()) { metas[address] = false; return false; }
    return std::exchange(found->second, false);
}
std::array<float, 4> ClearColor(const AmdGpu::ColorBuffer& c) {
    using DF = AmdGpu::DataFormat;
    const bool real = c.GetFixedNumberFormat() == AmdGpu::NumberFormat::Float;
    const uint32_t w0 = c.clear_word0, w1 = c.clear_word1;
    const auto half = [&](uint32_t v) {
        v &= 0xffff;
        if (!real) return float(v) / 65535.f;
        const int e = v >> 10 & 31;
        const float m = float(v & 1023) / 1024.f, value = e ? std::ldexp(1.f + m, e - 15) : std::ldexp(m, -14);
        return v >> 15 ? -value : value;
    };
    const auto byte = [](uint32_t v) { return float(v & 255) / 255.f; };
    switch (DF(c.info.format)) {
    case DF::Format8_8_8_8: return {byte(w0), byte(w0 >> 8), byte(w0 >> 16), byte(w0 >> 24)};
    case DF::Format16_16_16_16: return {half(w0), half(w0 >> 16), half(w1), half(w1 >> 16)};
    case DF::Format16_16: return {half(w0), half(w0 >> 16), 0, 1};
    case DF::Format16: return {half(w0), 0, 0, 1};
    case DF::Format32: return {std::bit_cast<float>(w0), 0, 0, 1};
    case DF::Format2_10_10_10: return {float(w0 & 1023) / 1023.f, float(w0 >> 10 & 1023) / 1023.f, float(w0 >> 20 & 1023) / 1023.f, float(w0 >> 30) / 3.f};
    default: return {byte(w0), byte(w0 >> 8), 0, 1};
    }
}

/* ---- Textures ---- */
struct Texture {
    DkImage image;
    Place place;
    DkImageFormat format = DkImageFormat_None;
    DkImageType type = DkImageType_2D;
    uint32_t levels = 1, slices = 1;
    uint64_t address = 0, span = 0, checked = 0, used = 0, uploaded = 0; // the last three: frames
    Video::Glance glance;
    Video::Looks::Ticket ticket; // for the next frame
    uint32_t news = 0; // Changes::Of(address) when it was read
    std::unordered_map<uint64_t, uint32_t> descriptors;
    bool bad = false;
};
Video::Changes changes; // by video_changed
std::unordered_map<uint64_t, Texture> textures;
Texture white;
/* In photos asked by hand, the draws with a texture read after a drawn surface that is not the first of the draw (on
   characters, the one that makes the shine) note the values their pixel shader gets: Video::Probe */
bool tell_program; // of the draw that is being made
constexpr uint32_t ProbeDraws = 256, ProbeBinding = 15, ProbeWords = Video::ProbeWords;
DkMemBlock probe_memory;
std::vector<size_t> probed; // the numbers of the draws, in order

void Upload(Texture& t, const Video::Decoded& d) {
    t.uploaded = frame;
    DkImageView view;
    dkImageViewDefaults(&view, &t.image);
    view.mipLevelCount = 1;
    for (uint32_t level = 0; level < d.levels; ++level) {
        Doing(VIDEO_COPY);
        const DkCopyBuf from = {Push(d.data[level].data(), uint32_t(d.data[level].size())), 0, 0};
        if (!from.addr) continue;
        const DkImageRect to = {0, 0, 0, std::max(d.width >> level, 1u), std::max(d.height >> level, 1u), d.volume ? std::max(d.slices >> level, 1u) : d.slices};
        view.mipLevelOffset = uint8_t(level);
        dkCmdBufCopyBufferToImage(cmd, &from, &view, &to, 0);
        stats.texture_bytes += d.data[level].size();
    }
    Barrier(DkBarrier_Full, DkInvalidateFlags_Image);
}
/* As it is in the program's memory, but with the buttons of this console (buttons.h) */
bool ReadTexture(const AmdGpu::Image& image, Video::Decoded& d) {
    if (!Video::Decode(image, true, 2048, d)) return false;
    const bool bc3 = d.dfmt == AmdGpu::DataFormat::FormatBc3;
    const bool icon = d.height == 64 && (d.width == 64 || d.width == 128) && (bc3 || d.dfmt == AmdGpu::DataFormat::Format8_8_8_8);
    if (!(icon || (bc3 && d.width == 256 && d.height == 256)) || d.levels != 1 || d.slices != 1) return true;
    const uint64_t name = Hash(d.data[0].data(), d.data[0].size());
    const Video::Button button = icon ? Video::ButtonOf(name) : Video::Button::None;
    if (button != Video::Button::None || name == Video::ButtonRing) {
        if (button != Video::Button::None) {
            auto ours = Video::ButtonData(button, d.width, d.height, bc3);
            if (ours.size() != d.data[0].size()) return true;
            d.data[0] = std::move(ours);
        } else Video::RingButtons(d.data[0]);
        static std::set<uint64_t> told;
        if (told.insert(name).second) Say("botão do Switch no lugar do que o jogo mostra: %016llx, %zu de %zu", (unsigned long long)name, told.size(), std::size(Video::ButtonTextures) + 1);
    }
    return true;
}
Texture* TextureFor(const AmdGpu::Image& image) {
    if (!image.Address()) return nullptr;
    const uint64_t key = Hash(&image, sizeof image);
    Texture& t = textures[key];
    t.used = frame;
    if (t.bad) return nullptr;
    if (t.place.chunk) {
        if (t.checked == frame || !Readable(t.address, t.span)) return &t;
        t.checked = frame;
        const auto* const memory = reinterpret_cast<const uint8_t*>(uintptr_t(t.address));
        if (const uint32_t news = changes.Of(t.address); news != t.news) {
            t.news = news;
            Video::Decoded again;
            if (ReadTexture(image, again)) Upload(t, again);
            t.glance.Take(memory, t.span);
            t.ticket = looks.AskGlance(memory, t.span, t.glance.Next());
            ++stats.reloaded;
            return &t;
        }
        const bool same = t.glance.Same(memory, t.span, looks.Get(t.ticket));
        t.ticket = looks.AskGlance(memory, t.span, t.glance.Next());
        if (same) return &t;
        t.glance.Take(memory, t.span); // before it is read: what comes in the meantime is new again
        Video::Decoded again;
        if (ReadTexture(image, again)) Upload(t, again);
        ++stats.reloaded;
        return &t;
    }
    t.news = changes.Of(image.Address()); // before it is read: what comes in the meantime is new again
    Video::Decoded d;
    const bool small = Video::Widened(image.GetDataFmt()); // Decode makes it larger
    t.format = small ? (image.GetNumberFmt() == AmdGpu::NumberFormat::Srgb ? DkImageFormat_RGBA8_Unorm_sRGB : DkImageFormat_RGBA8_Unorm) // as shadPS4, also for Uint
                     : FormatOf(image.GetDataFmt(), image.GetNumberFmt());
    if (t.format == DkImageFormat_None || !ReadTexture(image, d)) {
        if (t.format == DkImageFormat_None || Readable(image.Address(), 256)) {
            t.bad = true; // and not only for now
            ++stats.bad_textures;
            Say("textura que não sei ler: formato %u, número %u, organização %u, %ux%u", unsigned(image.GetDataFmt()), unsigned(image.GetNumberFmt()),
                unsigned(image.GetTileMode()), unsigned(image.width) + 1, unsigned(image.height) + 1);
        }
        return nullptr;
    }
    const bool cube = image.GetType() == AmdGpu::ImageType::Cube && d.slices % 6 == 0;
    t.type = d.volume ? DkImageType_3D : cube ? (d.slices > 6 ? DkImageType_CubemapArray : DkImageType_Cubemap) : d.slices > 1 ? DkImageType_2DArray : DkImageType_2D;
    t.levels = d.levels;
    t.slices = d.slices;
    if (!MakeImage(t.image, t.place, t.type, t.format, d.width, d.height, d.slices, d.levels, 0)) return nullptr;
    t.address = image.Address();
    t.span = d.span;
    t.glance.Take(reinterpret_cast<const uint8_t*>(uintptr_t(t.address)), t.span);
    t.checked = frame;
    Upload(t, d);
    ++stats.textures;
    return &t;
}
/* In photos asked by hand, the textures of what goes over the scene: one file for each, next to the photos. It gives the name, which is of
 * what is in the first level */
bool over_scene; // the draw that is being made is one of these
uint64_t SaveTexture(const AmdGpu::Image& image) {
    static std::set<uint64_t> saved;
    Video::Decoded d;
    if (!Video::Decode(image, true, 2048, d) || d.volume || d.data.empty()) return 0;
    const uint64_t name = Hash(d.data[0].data(), d.data[0].size());
    Video::DdsStart start;
    if (d.slices != 1 || !Video::StartDds(uint32_t(d.dfmt), d.width, d.height, uint32_t(d.data[0].size()), start) || !saved.insert(name).second) return name;
    const std::string folder = whole.substr(0, whole.rfind('/')) + "/texturas";
    mkdir(folder.c_str(), 0777);
    char file_name[96];
    snprintf(file_name, sizeof file_name, "/%016llx-%ux%u.dds", (unsigned long long)name, d.width, d.height);
    if (FILE* const file = fopen((folder + file_name).c_str(), "wb")) {
        fwrite(start.words, 1, start.bytes, file);
        fwrite(d.data[0].data(), 1, d.data[0].size(), file);
        fclose(file);
    }
    return name;
}
/* What has not been used for a while leaves, when the images take too much */
void Clean() {
    if (!(frame % 30)) modules.Settle(), translations.Settle();
    if (!(frame % 30))
        for (auto it = kept.begin(); it != kept.end();) {
            if (it->second.used + (it->second.place.chunk ? 600 : 60) > frame) { ++it; continue; }
            Release(it->second);
            it = kept.erase(it);
        }
    if (!(frame % 30))
        for (auto it = outputs.all.begin(); it != outputs.all.end();)
            if (const auto now = it++; now->second.used + 120 < frame) Drop(now);
    constexpr uint64_t Old = 120;
    const uint64_t Most = (700ull << 20) + (scale_asked * scale_asked - Video::Same * Video::Same) * (16ull << 20); // larger surfaces take more
    if (stats.image_bytes < Most || frame % 30) return;
    for (auto it = textures.begin(); it != textures.end();) {
        if (it->second.used + Old > frame || !it->second.place.chunk) { ++it; continue; }
        slots[slot].dead.push_back(it->second.place);
        for (const auto& d : it->second.descriptors) slots[slot].dead_descriptors.push_back(d.second);
        it = textures.erase(it);
        ++stats.evicted;
    }
}

/* ---- Shaders ---- */
using Shaders::Kind;
struct Ready {
    Shaders::Stage stage; // without the GLSL, when it came from the card
    Shaders::Fetch fetch;
    uint64_t resources = 0;  // what there was in the descriptors when it was translated
    uint64_t name = 0, near_name = 0; // of the modules
    uint64_t since = frame;           // when it was made
    uint32_t bytes = 0;
    DkShader shader, corners; // corners: the third point of a rectangle gives the fourth
    DkShader near;            // of a computation: SHADER_NEAR
    DkShader probe;           // the copy that notes what it gets: Video::Probe
    bool good = false, has_corners = false;
    bool waiting = false;     // from the card, and not used yet: without its modules
    int probe_state = 0;      // 1 made, -1 it could not be
};
std::unordered_map<uint64_t, std::vector<std::unique_ptr<Ready>>> ready;

DkQueue MakeQueue() {
    DkQueueMaker maker;
    dkQueueMakerDefaults(&maker, device);
    maker.flags = DkQueueFlags_Graphics | DkQueueFlags_Compute;
    /* deko3d writes each computation, about 1 KiB, in memory of the queue. When it is full, who submits waits for the video
     * card to get there: with the usual 64 KiB, a frame with a hundred of them stopped the processor until it was half drawn. */
    maker.commandMemorySize = 2 << 20;
    maker.flushThreshold = 256 << 10;
    maker.maxConcurrentComputeJobs = 1024;
    return dkQueueCreate(&maker);
}
/* Whose memory is there, or ends right before */
std::string Whose(uint64_t address) {
    uint64_t closest = ~0ull;
    std::string text = "longe de tudo o que é nosso";
    const auto look = [&](DkMemBlock block, const char* name) {
        if (!block) return;
        const uint64_t start = dkMemBlockGetGpuAddr(block), size = dkMemBlockGetSize(block);
        if (address < start || address - start >= closest) return;
        closest = address - start;
        char all[120];
        if (closest < size) snprintf(all, sizeof all, "dentro de %s, em %#llx de %#llx", name, (unsigned long long)closest, (unsigned long long)size);
        else snprintf(all, sizeof all, "%#llx depois do fim de %s", (unsigned long long)(closest - size), name);
        text = all;
    };
    static const char* const uses[] = {"texturas", "superfícies", "contas", "cópias que ficam"};
    for (const auto& chunk : chunks) look(chunk->block, uses[int(chunk->use)]);
    for (const Slot& s : slots) {
        look(s.ring, "o anel"), look(s.commands, "comandos"), look(s.clocks, "relógios"), look(s.weights, "pesos");
        for (DkMemBlock block : s.extra) look(block, "um bloco extra");
    }
    look(code_memory, "shaders"), look(table_memory, "tabelas"), look(constant_memory, "constantes"), look(mark_memory, "marcas"), look(swap_memory, "tela");
    return text;
}
void Recover(bool one) {
    static const char* const kinds[VIDEO_KINDS] = {"sombras", "cenário", "efeitos e interface", "efeitos menores", "contas", "cópias", "quadros gerados", "nada", "tela"};
    ++stats.faults;
    uint32_t words[32] = {};
    uint64_t address;
    const bool known = !nvGpuChannelGetErrorInfo(reinterpret_cast<uint8_t*>(queue) + 0x18, words); // switch/check_deko3d.sh knows that it is there
    char text[600];
    const std::string why = known ? Video::FaultText(words, address) : "sem dizer o motivo";
    snprintf(text, sizeof text, "a placa de vídeo parou (%llu), no quadro %llu: %s%s%s", (unsigned long long)stats.faults, (unsigned long long)frame, why.c_str(),
             known && words[0] == 1 ? ", " : "", known && words[0] == 1 ? Whose(address).c_str() : "");
    say(text);
    while (finished < sent && Mark(finished)) ++finished;
    const Video::Asked* const last = trail.Last();
    if (one && last && last->piece + 1 == sent) { // else, it was not a draw: a copy or a texture that goes to its place
        avoided.insert(last->what);
        snprintf(text, sizeof text, "foi este, que não é mais feito: %s, shaders %016llx+%016llx, %u pontos", kinds[last->kind], (unsigned long long)last->vertex, (unsigned long long)last->pixel, last->count);
    } else {
        const auto came = [](uint32_t of, uint32_t step) {
            const Slot& s = slots[of];
            return s.clocks && step < Clocks && last_clock && static_cast<const uint64_t*>(dkMemBlockGetCpuAddr(s.clocks))[2 * step + 1] > last_clock;
        };
        const auto some = trail.Missing(finished, came);
        snprintf(text, sizeof text, "de %llu pedaços fez %llu; estava em %s, com %zu pedidos: %s", (unsigned long long)sent, (unsigned long long)finished,
                 some.empty() ? "nada" : kinds[some[0].kind], some.size(), Video::Suspects(some, 8).c_str());
    }
    say(text);
    dkQueueDestroy(queue);
    queue = MakeQueue();
    for (Slot& s : slots) { // nothing of them will come
        s.used = s.weighing = false;
        s.backs.clear();
        s.kinds.clear();
        s.weighed.clear();
    }
    finished = sent;
    last_clock = 0;
    for (auto it = textures.begin(); it != textures.end();) { // it may not have got there
        if (!it->second.place.chunk || it->second.uploaded + Slots + 1 < frame) { ++it; continue; }
        slots[slot].dead.push_back(it->second.place);
        for (const auto& d : it->second.descriptors) slots[slot].dead_descriptors.push_back(d.second);
        it = textures.erase(it);
    }
    while (!outputs.all.empty()) Drop(outputs.all.begin());
    trail.Clear();
    careful = 3;
    Fresh();
    say("a placa de vídeo começou de novo");
}
/* What is going to be asked now. false: it is one that stops the video card */
bool Asking(uint64_t what, const Ready& first, const Ready* second, uint32_t count, int kind) {
    if (!avoided.empty() && avoided.contains(what)) { ++stats.skipped; return false; }
    trail.Add({.what = what, .vertex = first.name, .pixel = second ? second->name : 0, .piece = sent, .count = count, .slot = uint16_t(slot),
               .step = uint16_t(slots[slot].kinds.size()), .kind = uint8_t(kind), .is_new = first.since + Slots >= frame || (second && second->since + Slots >= frame)});
    return true;
}

/* How long a part of the making of a shader took */
struct Making {
    const int part;
    const uint64_t start = Now();
    ~Making() {
        const uint64_t took = Now() - start;
        stats.making[part] += took;
        stats.slowest[part] = std::max(stats.slowest[part], took);
    }
};
struct Placed { DkShader shader; uint32_t bytes; };
std::unordered_map<uint64_t, Placed> placed; // the modules in code_memory: many shaders come out the same
bool PutCode(uint64_t name, const void* module, size_t size) {
    const uint32_t at = code_used, bytes = (uint32_t(size) + DK_SHADER_CODE_ALIGNMENT - 1) & ~(DK_SHADER_CODE_ALIGNMENT - 1);
    if (at + bytes + DK_SHADER_CODE_UNUSABLE_SIZE > CodeBytes) { Say("sem lugar para mais shaders"); return false; }
    code_used += bytes;
    memcpy(static_cast<uint8_t*>(dkMemBlockGetCpuAddr(code_memory)) + at, module, size);
    DkShaderMaker maker;
    dkShaderMakerDefaults(&maker, code_memory, at);
    Placed one{{}, uint32_t(size)};
    dkShaderInitialize(&one.shader, &maker);
    Barrier(DkBarrier_None, DkInvalidateFlags_Shader);
    if (!dkShaderIsValid(&one.shader)) return false;
    placed.emplace(name, one);
    return true;
}
bool IsModule(const std::vector<uint8_t>& data) { return data.size() >= 512 && !memcmp(data.data(), "DKSH", 4); }
/* One that is ready: here, or in the card */
bool Take(uint64_t name, DkShader& out, Ready* of = nullptr) {
    auto found = placed.find(name);
    if (found == placed.end()) {
        const Making making{VIDEO_CARD};
        std::vector<uint8_t> data = modules.Read(name);
        if (!IsModule(data)) { // each one had its own file, before
            char path[512];
            snprintf(path, sizeof path, "%s/%016llx.dksh", folder.c_str(), (unsigned long long)name);
            FILE* file = folder.empty() ? nullptr : fopen(path, "rb");
            if (!file) return false;
            fseek(file, 0, SEEK_END);
            data.resize(size_t(std::max(ftell(file), 0l)));
            rewind(file);
            const bool whole = fread(data.data(), 1, data.size(), file) == data.size();
            fclose(file);
            if (!whole || !IsModule(data)) return false;
            modules.Add(name, data.data(), data.size());
        }
        if (!PutCode(name, data.data(), data.size())) return false;
        found = placed.find(name);
    }
    out = found->second.shader;
    if (of) of->bytes = found->second.bytes;
    return true;
}
bool Module(const std::string& glsl, int stage, DkShader& out, uint64_t* its_name = nullptr, Ready* of = nullptr) {
    const uint64_t name = Mix(Hash(glsl.data(), glsl.size()), VIDEO_SHADERS * 4 + stage);
    if (its_name) *its_name = name;
    if (Take(name, out, of)) return true;
    const Making making{VIDEO_COMPILATION};
    char messages[256];
    size_t size = 0;
    void* module = shader_compile(glsl.c_str(), stage, &size, messages, sizeof messages);
    if (!module) { Say("shader que não compilou: %s", messages); return false; }
    ++stats.compiled;
    modules.Add(name, module, size);
    const bool good = PutCode(name, module, size);
    free(module);
    return good && Take(name, out, of);
}
Shader::ShaderParams Params(const Regs& regs, HwStage hw) {
    return hw == HwStage::Vertex ? AmdGpu::GetParams(regs.vs_program) : hw == HwStage::Compute ? AmdGpu::GetParams(regs.cs_program) : AmdGpu::GetParams(regs.ps_program);
}
void Point(Ready& r, const Regs& regs, HwStage hw) { // at the user data of this draw
    const auto params = Params(regs, hw);
    r.stage.info->pgm_base = params.Base();
    r.stage.info->user_data = params.user_data;
    r.stage.info->RefreshFlatBuf();
}
/* What the translation takes from the descriptors, and not only from the code and the registers */
uint64_t Resources(const Ready& r) {
    const auto& info = *r.stage.info;
    const auto order = [](const AmdGpu::CompMapping& m) { return uint64_t(m.r) | uint64_t(m.g) << 4 | uint64_t(m.b) << 8 | uint64_t(m.a) << 12; };
    uint64_t hash = 1;
    if (info.has_fetch_shader) { // the code that reads the corners is apart, and another one may come with the same shader
        uint64_t address;
        memcpy(&address, info.user_data.data() + info.fetch_shader_sgpr_base, 8);
        address &= 0xfffffffffffc;
        for (int i = 0; i < 256; ++i) {
            if ((!i || !((address + 4 * i) & 4095)) && !Readable(address + 4 * i, 4)) break;
            const uint32_t word = reinterpret_cast<const uint32_t*>(uintptr_t(address))[i];
            hash = Mix(hash, word);
            if ((word & 0xffffff00) == 0xbe802000) break; // S_SETPC, the end
        }
    }
    if (r.fetch)
        for (const auto& a : r.fetch->attributes) {
            const auto v = a.GetSharp(info);
            hash = Mix(hash, uint64_t(AmdGpu::GetNumberClass(v.GetNumberFmt())) | order(v.DstSelect()) << 4 | uint64_t(a.GetStepRate()) << 20);
        }
    /* the rest as shadPS4's StageSpecialization: a translation is only good for the same kind of resources */
    for (const auto& b : info.buffers) {
        if (b.IsSpecial()) continue;
        const auto v = b.GetSharp(info);
        if (!v) { hash = Mix(hash, 0x6e6f6e65); continue; }
        uint64_t x = uint64_t(v.GetStride()) | uint64_t(v.swizzle_enable) << 14;
        if (info.sw_stage == Shader::SwStage::Compute) x |= uint64_t(v.base_address % 16 != 0) << 63; // shaders/patches/four_at_once.patch
        if (b.is_formatted) x |= uint64_t(v.GetDataFmt()) << 16 | uint64_t(v.GetNumberFmt()) << 22 | order(v.DstSelect()) << 26 | uint64_t(v.GetNumberConversion()) << 42;
        if (v.swizzle_enable) x |= uint64_t(v.index_stride) << 48 | uint64_t(v.element_size) << 50;
        hash = Mix(hash, x);
    }
    bool degamma = false;
    for (const auto& s : info.samplers) degamma |= s.GetSharp(info).force_degamma.Value() != 0;
    for (const auto& i : info.images) {
        const auto image = i.GetSharp(info);
        if (!image) { hash = Mix(hash, 0x6e6f6e65); continue; }
        uint64_t x = uint64_t(image.GetViewType(i.is_array)) | uint64_t(AmdGpu::IsInteger(image.GetNumberFmt())) << 8 | uint64_t(i.is_written) << 9 | uint64_t(image.IsCube()) << 10
                     | uint64_t(image.GetNumberConversion()) << 11 | uint64_t(i.NumBindings(info)) << 16;
        if (degamma) x |= uint64_t(Video::CardDegammas(image.GetDataFmt(), image.GetNumberFmt())) << 48;
        x |= i.is_written ? order(image.DstSelect()) << 32 : uint64_t(image.GetNumberFmt() == AmdGpu::NumberFormat::Srgb) << 32;
        hash = Mix(hash, x);
    }
    for (const auto& f : info.fmasks) {
        const auto image = f.GetSharp(info);
        hash = Mix(hash, uint64_t(image.width) | uint64_t(image.height) << 16);
    }
    for (const auto& s : info.samplers) {
        const auto sampler = s.GetSharp(info);
        hash = Mix(hash, uint64_t(sampler.force_unnormalized.Value()) | uint64_t(sampler.force_degamma.Value()) << 1);
    }
    return hash;
}
uint64_t Around(const uint32_t* raw) { // the registers that the translation looks at, as in boot/census.c
    const uint32_t* context = raw + 0xa000;
    uint64_t hash = Hash(context + 0x191, (0x1c6 - 0x191) * 4);
    for (int i = 0; i < 8; ++i) hash = Mix(hash, context[0x31c + 15 * i] & 0x1f7c);
    hash = Mix(hash, reinterpret_cast<const Regs*>(raw)->IsClipDisabled()); // also true for the rectangles, which need another vertex shader
    return Mix(Mix(Mix(hash, context[0x8e]), context[0x204]), context[0x207]);
}
struct Names { uint64_t resources, module, near; }; // before each translation, in the card
void Remember(uint64_t key, Ready& r, const Regs& regs, HwStage hw) {
    const auto saved = Shaders::Save(r.stage, r.fetch);
    Ready again; // what does not come back the same is not kept
    if (!Shaders::Load(saved.data(), saved.size(), again.stage, again.fetch) || Shaders::Save(again.stage, again.fetch) != saved) { ++stats.unlike; return; }
    Point(again, regs, hw);
    Point(r, regs, hw);
    if (Resources(again) != r.resources || again.stage.info->flattened_ud_buf != r.stage.info->flattened_ud_buf) { ++stats.unlike; return; }
    const Names names{r.resources, r.name, r.near_name};
    std::vector<uint8_t> data(sizeof names);
    memcpy(data.data(), &names, sizeof names);
    data.insert(data.end(), saved.begin(), saved.end());
    translations.Add(key, data.data(), data.size());
}
void Recall(uint64_t key, std::vector<std::unique_ptr<Ready>>& same) {
    for (size_t i = 0; i < translations.Count(key); ++i) {
        const auto data = translations.Read(key, i);
        Names names;
        auto r = std::make_unique<Ready>();
        if (data.size() < sizeof names || !Shaders::Load(data.data() + sizeof names, data.size() - sizeof names, r->stage, r->fetch)) continue;
        memcpy(&names, data.data(), sizeof names);
        r->resources = names.resources, r->name = names.module, r->near_name = names.near;
        r->waiting = true;
        same.push_back(std::move(r));
    }
}
uint32_t grown = Video::Same; // of the surfaces of the draw that is being made
/* Only a shader that is given the place of the pixel is another one there. The others are the ones of 720 lines, also in the card */
bool Differs(const Regs& regs, HwStage hw) {
    return grown != Video::Same && hw == HwStage::Fragment && (regs.ps_input_ena.pos_x_float_ena || regs.ps_input_ena.pos_y_float_ena);
}
Shaders::Stage Translated(const Regs& regs, HwStage hw) {
    Shaders::Stage stage = Shaders::Translate(regs, hw);
    if (Differs(regs, hw)) stage.glsl = Video::AsAsked(std::move(stage.glsl), grown);
    return stage;
}
/* around: Around of the same registers, or what a computation has instead */
Ready* ShaderFor(const uint32_t* raw, HwStage hw, uint64_t around) {
    const Regs& regs = *reinterpret_cast<const Regs*>(raw);
    const auto params = Params(regs, hw);
    const uint32_t* settings = raw + (hw == HwStage::Vertex ? 0x2c4a : hw == HwStage::Compute ? 0x2e12 : 0x2c0a);
    if (Differs(regs, hw)) around = Mix(around, grown); // Translated
    const uint64_t key = Mix(Mix(Mix(Mix(around, params.hash), settings[0]), settings[1]), uint64_t(hw));
    const auto [place, unknown] = ready.try_emplace(key);
    auto& same = place->second;
    if (unknown && translations.Count(key)) {
        const Making making{VIDEO_CARD};
        Recall(key, same);
    }
    for (auto r = same.begin(); r != same.end(); ++r) {
        if (!(*r)->good && !(*r)->stage.info) return nullptr; // it will fail again
        Point(**r, regs, hw);
        if (Resources(**r) != (*r)->resources) continue;
        if (!std::exchange((*r)->waiting, false)) {
            Ready* const found = r->get();
            std::iter_swap(same.begin(), r); // the next draw often wants the same one, and looks at them in order
            return found->good ? found : nullptr;
        }
        if (Take((*r)->name, (*r)->shader, r->get()) && (hw != HwStage::Compute || Take((*r)->near_name, (*r)->near))) {
            (*r)->good = true;
            ++stats.shaders;
            ++stats.recalled;
            Ready* const found = r->get(); // before the ones that are still waiting: each draw looks at them in order
            std::iter_swap(r, std::find_if(same.begin(), r, [](const auto& other) { return other->waiting; }));
            return found;
        }
        same.erase(r); // without its module, it has to be made again
        break;
    }
    same.push_back(std::make_unique<Ready>());
    Ready& r = *same.back();
    const int stage = hw == HwStage::Vertex ? SHADER_VERTEX : hw == HwStage::Compute ? SHADER_COMPUTE : SHADER_PIXEL;
    try {
        const Making making{VIDEO_TRANSLATION};
        r.stage = Translated(regs, hw);
        if (hw == HwStage::Vertex) r.fetch = Shader::Gcn::ParseFetchShader(*r.stage.info);
        Point(r, regs, hw);
        r.resources = Resources(r);
    } catch (const std::exception& e) {
        Say("shader que não traduziu: %s", e.what());
        r.stage.info.reset();
        ++stats.bad_shaders;
        return nullptr;
    }
    r.good = Module(r.stage.glsl, stage, r.shader, &r.name, &r) && (hw != HwStage::Compute || Module(r.stage.glsl + SHADER_NEAR, stage, r.near, &r.near_name));
    if (r.good) {
        const Making making{VIDEO_CARD};
        Remember(key, r, regs, hw);
    } else ++stats.bad_shaders;
    ++stats.shaders;
    return r.good ? &r : nullptr;
}

/* ---- A draw ---- */
DkBlendFactor Factor(AmdGpu::BlendControl::BlendFactor f) {
    using F = AmdGpu::BlendControl::BlendFactor;
    switch (f) {
    case F::Zero: return DkBlendFactor_Zero;
    case F::SrcColor: return DkBlendFactor_SrcColor;
    case F::OneMinusSrcColor: return DkBlendFactor_InvSrcColor;
    case F::SrcAlpha: return DkBlendFactor_SrcAlpha;
    case F::OneMinusSrcAlpha: return DkBlendFactor_InvSrcAlpha;
    case F::DstAlpha: return DkBlendFactor_DstAlpha;
    case F::OneMinusDstAlpha: return DkBlendFactor_InvDstAlpha;
    case F::DstColor: return DkBlendFactor_DstColor;
    case F::OneMinusDstColor: return DkBlendFactor_InvDstColor;
    case F::SrcAlphaSaturate: return DkBlendFactor_SrcAlphaSaturate;
    case F::ConstantColor: return DkBlendFactor_ConstColor;
    case F::OneMinusConstantColor: return DkBlendFactor_InvConstColor;
    case F::Src1Color: return DkBlendFactor_Src1Color;
    case F::InvSrc1Color: return DkBlendFactor_InvSrc1Color;
    case F::Src1Alpha: return DkBlendFactor_Src1Alpha;
    case F::InvSrc1Alpha: return DkBlendFactor_InvSrc1Alpha;
    case F::ConstantAlpha: return DkBlendFactor_ConstAlpha;
    case F::OneMinusConstantAlpha: return DkBlendFactor_InvConstAlpha;
    default: return DkBlendFactor_One;
    }
}
DkBlendOp Operation(AmdGpu::BlendControl::BlendFunc f) {
    using F = AmdGpu::BlendControl::BlendFunc;
    switch (f) {
    case F::Subtract: return DkBlendOp_Sub;
    case F::Min: return DkBlendOp_Min;
    case F::Max: return DkBlendOp_Max;
    case F::ReverseSubtract: return DkBlendOp_RevSub;
    default: return DkBlendOp_Add;
    }
}
/* The front of a triangle needs no care here: the console looks at it after it swaps the axis, where the PS4 does
 * (test_sides of switch/test_draw.c). */
struct Size { float x = 1, y = 1; }; // how many pixels of the image there are in one of the program
void SetViewport(const Regs& regs, const Size& size, bool& clamp) {
    DkViewport vp;
    DkViewportSwizzle order{DkSwizzle_PositiveX, DkSwizzle_PositiveY, DkSwizzle_PositiveZ, DkSwizzle_PositiveW};
    const auto& v = regs.viewports[0];
    const auto& on = regs.viewport_control;
    /* Depth from -w to w: the shader brings it to 0 to w, so here it starts where -w goes */
    const float zo = on.zoffset_enable ? v.zoffset : 0, zs = on.zscale_enable ? v.zscale : 1;
    const float near = regs.clipper_control.clip_space == AmdGpu::ClipSpace::MinusWToW ? zo - zs : zo;
    clamp = !regs.clipper_control.ZclipEnable() || regs.IsClipDisabled();
    if (regs.IsClipDisabled()) { // positions are pixels: the shader maps them to a window of 16384
        vp = {0, 0, 16384, 16384, near, zo + zs};
        order.y = DkSwizzle_NegativeY;
    } else {
        const float xo = on.xoffset_enable ? v.xoffset : 0, xs = on.xscale_enable ? v.xscale : 1;
        const float yo = on.yoffset_enable ? v.yoffset : 0, ys = on.yscale_enable ? v.yscale : 1;
        if (ys >= 0) order.y = DkSwizzle_NegativeY;
        vp = {xo - std::abs(xs), yo - std::abs(ys), std::abs(xs) * 2, std::abs(ys) * 2, near, zo + zs};
    }
    vp.x *= size.x, vp.width *= size.x, vp.y *= size.y, vp.height *= size.y;
    dkCmdBufSetViewports(cmd, 0, &vp, 1);
    dkCmdBufSetViewportSwizzles(cmd, 0, &order, 1);
}
DkScissor ScissorOf(const Regs& regs, uint32_t width, uint32_t height) {
    int left = 0, top = 0, right = int(width), bottom = int(height);
    const auto cut = [&](int l, int t, int r, int b) { if (!(l | t | r | b)) return; left = std::max(left, l); top = std::max(top, t); right = std::min(right, r); bottom = std::min(bottom, b); };
    cut(regs.screen_scissor.top_left_x, regs.screen_scissor.top_left_y, regs.screen_scissor.bottom_right_x, regs.screen_scissor.bottom_right_y);
    cut(int(regs.generic_scissor.top_left_x), int(regs.generic_scissor.top_left_y), int(regs.generic_scissor.bottom_right_x), int(regs.generic_scissor.bottom_right_y));
    const auto& own = regs.viewport_scissors[0];
    if (regs.mode_control.vport_scissor_enable) cut(int(own.top_left_x), int(own.top_left_y), int(own.bottom_right_x), int(own.bottom_right_y));
    return {uint32_t(left), uint32_t(top), uint32_t(std::max(right - left, 0)), uint32_t(std::max(bottom - top, 0))};
}
DkScissor Sized(const DkScissor& s, const Size& size) { // what ends where another one starts still does
    const auto at = [](uint32_t place, float by) { return uint32_t(std::lround(float(place) * by)); };
    const uint32_t left = at(s.x, size.x), top = at(s.y, size.y);
    return {left, top, at(s.x + s.width, size.x) - left, at(s.y + s.height, size.y) - top};
}
void SetState(const Regs& regs, const uint32_t count, Target* const* color, const Target* depth, bool clamp) {
    DkColorState cs;
    DkColorWriteState cw;
    DkBlendState blend[MostTargets];
    dkColorStateDefaults(&cs);
    dkColorWriteStateDefaults(&cw);
    for (uint32_t i = 0; i < MostTargets; ++i) {
        uint32_t mask = 0;
        dkBlendStateDefaults(&blend[i]);
        if (i < count && color[i]) { // the mask has the components of the shader, and the image the order of the memory
            const uint32_t wanted = regs.color_target_mask.GetMask(i) & regs.color_shader_mask.GetMask(i);
            const AmdGpu::CompMapping order = regs.color_buffers[i].Swizzle();
            for (uint32_t c = 0; c < 4; ++c) mask |= (wanted >> order.Map(c) & 1) << c;
            const auto& b = regs.blend_control[i];
            if (b.enable) {
                dkColorStateSetBlendEnable(&cs, i, true);
                const bool own = b.separate_alpha_blend;
                dkBlendStateSetFactors(&blend[i], Factor(b.color_src_factor), Factor(b.color_dst_factor), Factor(own ? b.alpha_src_factor : b.color_src_factor),
                                       Factor(own ? b.alpha_dst_factor : b.color_dst_factor));
                dkBlendStateSetOps(&blend[i], Operation(b.color_func), Operation(own ? b.alpha_func : b.color_func));
            }
        }
        dkColorWriteStateSetMask(&cw, i, mask);
    }
    dkCmdBufBindColorState(cmd, &cs);
    dkCmdBufBindColorWriteState(cmd, &cw);
    dkCmdBufBindBlendStates(cmd, 0, blend, MostTargets);
    dkCmdBufSetBlendConst(cmd, regs.blend_constants[0], regs.blend_constants[1], regs.blend_constants[2], regs.blend_constants[3]);
    DkDepthStencilState ds;
    dkDepthStencilStateDefaults(&ds);
    const auto& dc = regs.depth_control;
    ds.depthTestEnable = depth && dc.depth_enable;
    ds.depthWriteEnable = depth && dc.depth_enable && dc.depth_write_enable;
    ds.depthCompareOp = DkCompareOp(1 + uint32_t(dc.depth_func));
    if (HasStencil(regs, depth) && dc.stencil_enable) { // as shadPS4's UpdateDepthStencilState
        const auto& sc = regs.stencil_control;
        using SF = AmdGpu::StencilFunc;
        const bool two = dc.backface_enable;
        ds.stencilTestEnable = true;
        ds.stencilFrontFailOp = StencilOpOf(sc.stencil_fail_front);
        ds.stencilFrontPassOp = StencilOpOf(sc.stencil_zpass_front);
        ds.stencilFrontDepthFailOp = StencilOpOf(sc.stencil_zfail_front);
        ds.stencilFrontCompareOp = DkCompareOp(1 + uint32_t(dc.stencil_ref_func));
        ds.stencilBackFailOp = two ? StencilOpOf(sc.stencil_fail_back) : ds.stencilFrontFailOp;
        ds.stencilBackPassOp = two ? StencilOpOf(sc.stencil_zpass_back) : ds.stencilFrontPassOp;
        ds.stencilBackDepthFailOp = two ? StencilOpOf(sc.stencil_zfail_back) : ds.stencilFrontDepthFailOp;
        ds.stencilBackCompareOp = DkCompareOp(1 + uint32_t(two ? dc.stencil_bf_func : dc.stencil_ref_func));
        const bool clearing = regs.depth_render_control.stencil_clear_enable;
        const auto set = [&](DkFace face, const AmdGpu::StencilRefMask& m, SF fail, SF pass, SF behind) {
            const bool op = fail == SF::ReplaceOp || pass == SF::ReplaceOp || behind == SF::ReplaceOp; // it writes stencil_op_val
            dkCmdBufSetStencil(cmd, face, clearing ? 0 : m.stencil_write_mask, op ? m.stencil_op_val : m.stencil_test_val, m.stencil_mask);
        };
        set(DkFace_Front, regs.stencil_ref_front, sc.stencil_fail_front, sc.stencil_zpass_front, sc.stencil_zfail_front);
        if (two) set(DkFace_Back, regs.stencil_ref_back, sc.stencil_fail_back, sc.stencil_zpass_back, sc.stencil_zfail_back);
        else set(DkFace_Back, regs.stencil_ref_front, sc.stencil_fail_front, sc.stencil_zpass_front, sc.stencil_zfail_front);
        ++stats.stencil;
    }
    dkCmdBufBindDepthStencilState(cmd, &ds);
    DkRasterizerState rs;
    dkRasterizerStateDefaults(&rs);
    const auto& pc = regs.polygon_control;
    rs.cullMode = regs.primitive_type == AmdGpu::PrimitiveType::RectList ? DkFace_None
                  : pc.cull_front && pc.cull_back ? DkFace_FrontAndBack : pc.cull_front ? DkFace_Front : pc.cull_back ? DkFace_Back : DkFace_None;
    rs.frontFace = pc.front_face == AmdGpu::FrontFace::Clockwise ? DkFrontFace_CW : DkFrontFace_CCW;
    rs.depthClampEnable = clamp;
    dkCmdBufBindRasterizerState(cmd, &rs);
}
/* The numbers and the buffers of a stage */
void BindBuffers(Ready& r, const Regs& regs, DkStage stage, uint32_t instance) {
    auto& info = *r.stage.info;
    Shader::PushData push{};
    const auto& v = regs.viewports[0];
    const auto& on = regs.viewport_control;
    push.xoffset = on.xoffset_enable ? v.xoffset : 0.f;
    push.xscale = on.xscale_enable ? v.xscale : 1.f;
    push.yoffset = on.yoffset_enable ? v.yoffset : 0.f;
    push.yscale = on.yscale_enable ? v.yscale : 1.f;
    Shader::Backend::Bindings bindings{};
    info.PushUd(bindings, push);
    const bool computes = stage == DkStage_Compute;
    const uint32_t count = uint32_t(info.buffers.size());
    for (uint32_t turn = 0; turn < (computes ? 2 * count : count); ++turn) { // what it reads comes first
        const uint32_t i = turn % count;
        if (i >= DK_NUM_STORAGE_BUFS) continue;
        push.AddOffset(i, 0);
        const auto in = [&](const std::vector<int>& all) { return std::find(all.begin(), all.end(), int(i)) != all.end(); };
        const bool stored = in(r.stage.buffers), constant = in(r.stage.constants);
        if (!stored && !constant) continue;
        const auto& b = info.buffers[i];
        const bool writes = computes && b.is_written && !b.IsSpecial();
        if (writes != (turn >= count)) continue;
        static const uint32_t zero[4] = {};
        DkGpuAddr at = 0;
        uint32_t bytes = 0;
        const void* from = zero;
        if (b.buffer_type == Shader::BufferType::Flatbuf) {
            bytes = uint32_t(info.FlatUserData().size() * 4);
            if (bytes) at = Push(from = info.FlatUserData().data(), bytes);
        } else if (!b.IsSpecial()) {
            const auto sharp = b.GetSharp(info);
            bytes = std::min<uint32_t>(sharp.GetSize(), computes ? MostComputed : MostBuffer);
            if (writes && bytes) at = Computed(sharp.base_address, bytes);
            if (at) {}
            else if (Readable(sharp.base_address, bytes)) { at = Newest(sharp.base_address, bytes); from = reinterpret_cast<const void*>(uintptr_t(sharp.base_address)); }
            else bytes = 0;
        }
        if (!bytes) { at = Push(from = zero, sizeof zero); bytes = sizeof zero; }
        if (!at) { at = dkMemBlockGetGpuAddr(constant_memory) + (writes ? NothingWritten : Nothing); bytes = sizeof zero; } // there was no memory
        if (stored) dkCmdBufBindStorageBuffer(cmd, stage, i, at, bytes);
        if (constant) {
            const uint32_t some = std::min(bytes, Shaders::ConstantBytes);
            if (at & (DK_UNIFORM_BUF_ALIGNMENT - 1)) { // in the middle of what the video card computed
                const Room room = Reserve(some);
                if (room.gpu) {
                    dkCmdBufCopyBuffer(cmd, at, room.gpu, some);
                    Barrier(DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_Shader);
                }
                at = room.gpu;
            }
            if (at) dkCmdBufBindUniformBuffer(cmd, stage, Shaders::FirstConstants + i, at, some);
        }
        if (tracing && stage == DkStage_Fragment && regs.primitive_type == AmdGpu::PrimitiveType::RectList && bytes >= 4) { // the whole screen at once
            const uint32_t some = std::min(bytes / 4, 16u);
            float numbers[16];
            memcpy(numbers, from, some * 4);
            Trace(" | números %u (%u):", i, bytes);
            for (uint32_t n = 0; n < some; ++n) Trace(" %.4g", double(numbers[n]));
        }
    }
    if (computes) { // in the ring: what is pushed only waits for the draws
        uint8_t numbers[256] = {};
        memcpy(numbers, &push, sizeof push);
        dkCmdBufBindUniformBuffer(cmd, stage, 0, Push(numbers, sizeof numbers), sizeof numbers);
        return;
    }
    const uint32_t index = stage == DkStage_Vertex ? 0 : 1;
    const DkGpuAddr numbers = dkMemBlockGetGpuAddr(constant_memory) + index * 512, first = numbers + 256;
    dkCmdBufPushConstants(cmd, numbers, 256, 0, sizeof push, &push);
    dkCmdBufBindUniformBuffer(cmd, stage, 0, numbers, 256);
    if (r.stage.uses_base_instance) {
        const uint32_t block[4] = {instance, 0, 0, 0};
        dkCmdBufPushConstants(cmd, first, 256, 0, sizeof block, block);
        dkCmdBufBindUniformBuffer(cmd, stage, 1, first, 256);
    }
}
void BindTextures(Ready& r, DkStage stage, const Target* const* color, uint32_t colors, const Target* depth) {
    bool after_surface = false;
    uint32_t regular = 0;
    const auto& info = *r.stage.info;
    for (size_t i = 0; i < r.stage.textures.size(); ++i) {
        const auto& t = r.stage.textures[i];
        const Kind kind = t.kind;
        const auto image = info.images[size_t(t.image)].GetSharp(info);
        uint32_t id = 0, sampler = 0;
        const bool degamma = t.sampler >= 0 && info.samplers[size_t(t.sampler)].GetSharp(info).force_degamma && Video::CardDegammas(image.GetDataFmt(), image.GetNumberFmt());
        const uint64_t look = Mix(Mix(Hash(&image, sizeof image), uint64_t(kind)), degamma ? 2 : 1);
        const auto view_type = [&](DkImageView& view) {
            view.type = kind == Kind::Array ? DkImageType_2DArray : kind == Kind::Volume ? DkImageType_3D : kind == Kind::Cube ? DkImageType_Cubemap : DkImageType_2D;
            if (kind == Kind::Flat || kind == Kind::Shadow) view.layerCount = 1;
            if (kind == Kind::Cube) view.layerCount = 6;
        };
        if (const uint32_t* const known = tracing ? nullptr : pictures.Find(look)) {
            sampler = t.sampler >= 0 ? SamplerFor(info.samplers[size_t(t.sampler)].GetSharp(info), kind == Kind::Shadow) : 0;
            if (t.unit < int(MostUnits)) dkCmdBufBindTexture(cmd, stage, uint32_t(t.unit), dkMakeTextureHandle(*known, sampler));
            continue;
        }
        auto found = targets.find(image.Address());
        bool bound = found != targets.end() && depth == &found->second; // this draw is made on it
        for (uint32_t c = 0; c < colors && found != targets.end(); ++c) bound |= color[c] == &found->second;
        if (found != targets.end() && found->second.place.chunk && found->second.checked != frame && !bound) {
            Target& t = found->second;
            t.checked = frame;
            if (t.last != serial && Readable(image.Address(), t.bytes) && Sample(image.Address(), t.bytes, Few) != t.sum) {
                Forget(t);
                targets.erase(found);
                found = targets.end();
                ++stats.replaced;
            }
        }
        if (found != targets.end() && found->second.place.chunk && (kind == Kind::Flat || kind == Kind::Array || kind == Kind::Shadow)) { // something that was drawn
            stats.feedback += bound;
            WaitDraws(found->second.last);
            Target& target = Cut(found->second, uint32_t(image.width) + 1, uint32_t(image.height) + 1, bound);
            auto& made = target.descriptors[look];
            if (!made) {
                DkImageView view;
                dkImageViewDefaults(&view, &target.image);
                const DkImageFormat format = FormatOf(image.GetDataFmt(), image.GetNumberFmt());
                if (!IsDepth(target.format) && format != DkImageFormat_None && ShapeOf(image.GetDataFmt(), image.GetNumberFmt()) == found->second.shape) view.format = format;
                if (degamma) view.format = Degammed(view.format ? view.format : target.format);
                SetSwizzle(view, image.DstSelect());
                view_type(view);
                made = Describe(view);
            }
            id = made;
            after_surface = true;
            Trace(" | lê a superfície %#llx, %ux%u", (unsigned long long)image.Address(), uint32_t(image.width) + 1, uint32_t(image.height) + 1);
        } else if (Texture* own = TextureFor(image); own && (kind == Kind::Volume) == (own->type == DkImageType_3D) && (kind != Kind::Cube || own->slices >= 6)) {
            auto& made = own->descriptors[look];
            if (!made) {
                DkImageView view;
                dkImageViewDefaults(&view, &own->image);
                using CS = AmdGpu::CompSwizzle;
                const bool small = Video::Widened(image.GetDataFmt()); // Decode already put the colors in order: DstSelect would change it again
                SetSwizzle(view, small ? AmdGpu::CompMapping{CS(image.dst_sel_x), CS(image.dst_sel_y), CS(image.dst_sel_z), CS(image.dst_sel_w)} : image.DstSelect());
                view_type(view);
                if (degamma) view.format = Degammed(own->format);
                made = Describe(view);
            }
            id = made;
            if (id && found == targets.end()) pictures.Add(look, id);
            Trace(" | textura %ux%u, formato %u, linha %u, organização %u, tipo %u, %u níveis", uint32_t(image.width) + 1, uint32_t(image.height) + 1, uint32_t(image.GetDataFmt()),
                  image.Pitch(), uint32_t(image.GetTileMode()), uint32_t(image.GetType()), uint32_t(image.NumLevels()));
            if (tracing && over_scene && !whole.empty() && kind == Kind::Flat) Trace(", nome %016llx", (unsigned long long)SaveTexture(image));
            const bool shine = after_surface && regular++ > 0 && kind == Kind::Flat && stage == DkStage_Fragment;
            tell_program |= shine;
        } else Trace(" | sem textura");
        Trace(", número %u, cores %u%u%u%u", uint32_t(image.GetNumberFmt()), uint32_t(image.dst_sel_x), uint32_t(image.dst_sel_y), uint32_t(image.dst_sel_z), uint32_t(image.dst_sel_w));
        if (t.sampler >= 0) {
            const auto sharp = info.samplers[size_t(t.sampler)].GetSharp(info);
            sampler = SamplerFor(sharp, kind == Kind::Shadow);
            Trace(", amostra: bordas %u %u, filtros %u %u, níveis %u, viés %g, de %g a %g, aniso %u, em pixels %u, gama %u", uint32_t(sharp.clamp_x.Value()), uint32_t(sharp.clamp_y.Value()),
                  uint32_t(sharp.xy_mag_filter.Value()), uint32_t(sharp.xy_min_filter.Value()), uint32_t(sharp.mip_filter.Value()), double(sharp.LodBias()), double(sharp.MinLod()),
                  double(sharp.MaxLod()), uint32_t(sharp.max_aniso.Value()), uint32_t(sharp.force_unnormalized.Value()), uint32_t(sharp.force_degamma.Value()));
        }
        if (t.unit < int(MostUnits)) dkCmdBufBindTexture(cmd, stage, uint32_t(t.unit), dkMakeTextureHandle(id, sampler));
    }
}
bool InputFormat(AmdGpu::DataFormat d, AmdGpu::NumberFormat n, DkVtxAttribState& a) {
    using DF = AmdGpu::DataFormat;
    using NF = AmdGpu::NumberFormat;
    switch (d) {
    case DF::Format8: a.size = DkVtxAttribSize_1x8; break;
    case DF::Format8_8: a.size = DkVtxAttribSize_2x8; break;
    case DF::Format8_8_8_8: a.size = DkVtxAttribSize_4x8; break;
    case DF::Format16: a.size = DkVtxAttribSize_1x16; break;
    case DF::Format16_16: a.size = DkVtxAttribSize_2x16; break;
    case DF::Format16_16_16_16: a.size = DkVtxAttribSize_4x16; break;
    case DF::Format32: a.size = DkVtxAttribSize_1x32; break;
    case DF::Format32_32: a.size = DkVtxAttribSize_2x32; break;
    case DF::Format32_32_32: a.size = DkVtxAttribSize_3x32; break;
    case DF::Format32_32_32_32: a.size = DkVtxAttribSize_4x32; break;
    case DF::Format2_10_10_10: a.size = DkVtxAttribSize_10_10_10_2; break;
    case DF::Format10_11_11:
    case DF::Format11_11_10: a.size = DkVtxAttribSize_11_11_10; break;
    default: return false;
    }
    switch (n) {
    case NF::Unorm: a.type = DkVtxAttribType_Unorm; break;
    case NF::Snorm:
    case NF::SnormNz: a.type = DkVtxAttribType_Snorm; break;
    case NF::Uscaled: a.type = DkVtxAttribType_Uscaled; break;
    case NF::Sscaled: a.type = DkVtxAttribType_Sscaled; break;
    case NF::Uint: a.type = DkVtxAttribType_Uint; break;
    case NF::Sint: a.type = DkVtxAttribType_Sint; break;
    default: a.type = DkVtxAttribType_Float; break;
    }
    return true;
}
/* Only what the draw can reach goes to the ring; what is side by side goes once */
void BindInputs(const Ready& r, const Regs& regs, uint32_t vertices, uint32_t instances) {
    using Rate = Shader::Gcn::VertexAttribute::InstanceIdType;
    DkVtxAttribState attributes[MostInputs];
    DkVtxBufferState states[MostInputs] = {};
    DkBufExtents buffers[MostInputs] = {};
    struct Input { uint32_t location; uint64_t base; uint32_t stride, bytes, divisor; } inputs[MostInputs];
    uint32_t count = 0, last = 0, used = 0;
    for (auto& a : attributes) { a = {}; a.isFixed = 1; a.size = DkVtxAttribSize_1x32; a.type = DkVtxAttribType_Float; }
    if (r.fetch)
        for (const auto& a : r.fetch->attributes) {
            const uint32_t location = a.semantic;
            if (location >= MostInputs || count == MostInputs) continue;
            const auto v = a.GetSharp(*r.stage.info);
            Trace(" | ponto %u: %#llx, formato %u número %u cores %u%u%u%u, de %u", location, (unsigned long long)v.base_address, uint32_t(v.GetDataFmt()), uint32_t(v.GetNumberFmt()),
                  uint32_t(v.dst_sel_x), uint32_t(v.dst_sel_y), uint32_t(v.dst_sel_z), uint32_t(v.dst_sel_w), uint32_t(v.GetStride()));
            if (!v.base_address || !InputFormat(v.GetDataFmt(), v.GetNumberFmt(), attributes[location])) { ++stats.bad_inputs; continue; }
            const auto rate = a.GetStepRate();
            const uint32_t divisor = rate == Rate::None ? 0 : rate == Rate::OverStepRate0 ? regs.vgt_instance_step_rate_0
                                     : rate == Rate::OverStepRate1 ? regs.vgt_instance_step_rate_1 : 1;
            const uint64_t reach = uint64_t(rate == Rate::None ? vertices : instances / std::max(divisor, 1u) + 1) * v.GetStride() + 16;
            inputs[count++] = {location, v.base_address, uint32_t(v.GetStride()), uint32_t(std::min<uint64_t>(reach, std::max<uint32_t>(v.GetSize(), 16))), divisor};
            last = std::max(last, location + 1);
        }
    bool done[MostInputs] = {};
    for (uint32_t i = 0; i < count; ++i) {
        if (done[i]) continue;
        const auto near = [&](const Input& a) {
            return a.stride == inputs[i].stride && a.divisor == inputs[i].divisor && a.stride && (a.base > inputs[i].base ? a.base - inputs[i].base : inputs[i].base - a.base) < a.stride;
        };
        uint64_t start = inputs[i].base, end = start + inputs[i].bytes;
        for (uint32_t j = i + 1; j < count; ++j) if (!done[j] && near(inputs[j])) { start = std::min(start, inputs[j].base); end = std::max(end, inputs[j].base + inputs[j].bytes); }
        const bool good = end - start <= RingBytes / 2 && Readable(start, end - start);
        if (good) {
            buffers[used] = {Newest(start, uint32_t(end - start)), uint32_t(end - start)};
            if (!buffers[used].addr) buffers[used] = {dkMemBlockGetGpuAddr(constant_memory) + Nothing, 256};
            states[used] = {inputs[i].stride, inputs[i].divisor};
        } else ++stats.bad_inputs;
        for (uint32_t j = i; j < count; ++j)
            if (j == i || (!done[j] && near(inputs[j]))) {
                done[j] = true;
                DkVtxAttribState& a = attributes[inputs[j].location];
                a.isFixed = !good;
                a.bufferId = used;
                a.offset = uint32_t(inputs[j].base - start);
            }
        used += good;
    }
    dkCmdBufBindVtxAttribState(cmd, attributes, last);
    dkCmdBufBindVtxBufferState(cmd, states, used);
    /* One at a time: deko3d 0.5.0 asks for 5 words for each, and writes 6. With three, what is past the end of a block of
     * commands was written too, and the video card stops. OlympusPort found it. One always fits. */
    for (uint32_t i = 0; i < used; ++i) dkCmdBufBindVtxBuffers(cmd, i, buffers + i, 1);
}
int fills_asked = 1; // by video_fills
/* A draw that writes no color and puts the same depth in all there is to draw on, as games do to clear it, is done as a
 * clear: 4096x4096 pixels take the video card more than a millisecond, and a clear almost nothing. After one it also knows
 * at once which corners are behind the others. In doubt, false, and it is drawn. The scissors are already set. */
bool Filled(const Regs& regs, const VideoDraw& draw, const Ready& vertex, const Target* depth, const DkScissor& area, uint32_t first_vertex, int kind) {
    const auto& dc = regs.depth_control;
    if (!depth || !dc.depth_enable || !dc.depth_write_enable || dc.depth_func != AmdGpu::CompareFunc::Always || draw.count > 6) return false;
    const auto no = [](int why) { ++stats.slow_fills; ++stats.fill_problems[why]; return false; };
    using P = AmdGpu::PrimitiveType;
    const bool rectangle = regs.primitive_type == P::RectList, strip = regs.primitive_type == P::TriangleStrip;
    const uint32_t count = rectangle ? 3 : 4;
    if (!fills_asked || (!rectangle && !strip && regs.primitive_type != P::QuadList && regs.primitive_type != P::TriangleFan) || draw.count != count || draw.index_size || draw.instances > 1) return no(VIDEO_FILL_SHAPE);
    const auto& pc = regs.polygon_control;
    const uint32_t clip = reinterpret_cast<const uint32_t*>(&regs)[0xa204], sides = reinterpret_cast<const uint32_t*>(&regs)[0xa205];
    if (dc.depth_bounds_enable || regs.clipper_control.clip_disable || clip & (0x3f | 1 << 22) || (!rectangle && (pc.cull_front || pc.cull_back)) || sides >> 3 & 3 || sides & 0x3800 || !area.width || !area.height) return no(VIDEO_FILL_STATE);
    uint8_t mask = 0, value = 0;
    if (HasStencil(regs, depth) && dc.stencil_enable) { // as in SetState
        const auto& sc = regs.stencil_control;
        using SF = AmdGpu::StencilFunc;
        if (dc.stencil_ref_func != AmdGpu::CompareFunc::Always) return no(VIDEO_FILL_STENCIL);
        if (dc.backface_enable && (dc.stencil_bf_func != dc.stencil_ref_func || sc.stencil_fail_back != sc.stencil_fail_front || sc.stencil_zpass_back != sc.stencil_zpass_front ||
                                   sc.stencil_zfail_back != sc.stencil_zfail_front || memcmp(&regs.stencil_ref_back, &regs.stencil_ref_front, sizeof regs.stencil_ref_front))) return no(VIDEO_FILL_STENCIL);
        const auto& m = regs.stencil_ref_front;
        const DkStencilOp op = StencilOpOf(sc.stencil_zpass_front);
        if (op != DkStencilOp_Keep && op != DkStencilOp_Zero && op != DkStencilOp_Replace) return no(VIDEO_FILL_STENCIL);
        if (op != DkStencilOp_Keep && !regs.depth_render_control.stencil_clear_enable) mask = uint8_t(m.stencil_write_mask);
        const bool own = sc.stencil_fail_front == SF::ReplaceOp || sc.stencil_zpass_front == SF::ReplaceOp || sc.stencil_zfail_front == SF::ReplaceOp;
        if (op == DkStencilOp_Replace) value = uint8_t(own ? m.stencil_op_val : m.stencil_test_val);
    }
    if (vertex.stage.position.terms.empty() || !vertex.fetch) return no(VIDEO_FILL_SHADER);
    const auto& info = *vertex.stage.info;
    const auto read = [](uint64_t address, float& to) {
        bool computed = false;
        outputs.Over(address, 4, [&](auto) { computed = true; });
        if (computed || !Readable(address, 4)) return false;
        memcpy(&to, reinterpret_cast<const void*>(uintptr_t(address)), 4);
        video_reads(address, 4);
        return true;
    };
    const auto constant = [&](uint32_t number, uint32_t index, float& to) {
        if (number >= info.buffers.size() || info.buffers[number].IsSpecial()) return false;
        const auto sharp = info.buffers[number].GetSharp(info);
        return 4 * uint64_t(index) + 4 <= sharp.GetSize() && read(sharp.base_address + 4 * uint64_t(index), to);
    };
    const auto& v = regs.viewports[0];
    const auto& on = regs.viewport_control;
    const float xo = on.xoffset_enable ? v.xoffset : 0, xs = on.xscale_enable ? v.xscale : 1, yo = on.yoffset_enable ? v.yoffset : 0, ys = on.yscale_enable ? v.yscale : 1;
    const float zo = on.zoffset_enable ? v.zoffset : 0, zs = on.zscale_enable ? v.zscale : 1;
    Video::Corner corners[4];
    for (uint32_t i = 0; i < count; ++i) {
        const auto input = [&](uint32_t location, uint32_t part, float& to) {
            for (const auto& a : vertex.fetch->attributes) {
                if (a.semantic != location) continue;
                using D = AmdGpu::DataFormat;
                const auto s = a.GetSharp(info);
                const D format = s.GetDataFmt();
                const uint32_t parts = format == D::Format32_32 ? 2 : format == D::Format32_32_32 ? 3 : format == D::Format32_32_32_32 ? 4 : 0;
                if (!parts || s.GetNumberFmt() != AmdGpu::NumberFormat::Float || a.GetStepRate() != Shader::Gcn::VertexAttribute::InstanceIdType::None) return false;
                if (part >= parts) { to = part == 3; return true; }
                const uint64_t at = uint64_t(first_vertex + i) * s.GetStride() + 4 * part;
                return at + 4 <= s.GetSize() && read(s.base_address + at, to);
            }
            return false;
        };
        float p[4];
        if (!vertex.stage.position.Find(p, input, constant)) return no(VIDEO_FILL_MEMORY);
        const float first = regs.clipper_control.clip_space == AmdGpu::ClipSpace::MinusWToW ? -p[3] : 0;
        if (rectangle ? p[3] != 1 : !(p[3] > 0)) return no(VIDEO_FILL_PLACE);
        if (!(p[2] >= first) || !(p[2] <= p[3])) return no(VIDEO_FILL_PLACE);
        corners[i] = {xo + xs * p[0] / p[3], yo + ys * p[1] / p[3], zo + zs * p[2] / p[3]};
    }
    if (strip) std::swap(corners[2], corners[3]);
    if (rectangle) {
        const Video::Corner three[3] = {corners[0], corners[1], corners[2]};
        if (!Video::Fourth(three, corners)) return no(VIDEO_FILL_PLACE);
    }
    const float left = float(area.x), top = float(area.y), right = left + float(area.width), bottom = top + float(area.height);
    const bool seen = xo - std::abs(xs) <= left + .25f && xo + std::abs(xs) >= right - .25f && yo - std::abs(ys) <= top + .25f && yo + std::abs(ys) >= bottom - .25f; // nothing is drawn out of it
    if (!seen || !Video::Fills(corners, left, top, right, bottom)) {
        static int told;
        if (fills_asked && told++ < 3)
            Say("retângulo de profundidade desenhado: cantos %g %g, %g %g, %g %g, %g %g, profundidades %g %g %g %g, em %g %g a %g %g", double(corners[0].x), double(corners[0].y), double(corners[1].x), double(corners[1].y), double(corners[2].x),
                double(corners[2].y), double(corners[3].x), double(corners[3].y), double(corners[0].z), double(corners[1].z), double(corners[2].z), double(corners[3].z), double(left), double(top), double(right), double(bottom));
        return no(VIDEO_FILL_PLACE);
    }
    Doing(kind);
    dkCmdBufClearDepthStencil(cmd, true, corners[0].z, mask, value);
    slots[slot].apart = true;
    ++stats.fills;
    stats.filled += uint64_t(area.width) * area.height;
    return true;
}
/* False: there is nothing else to do in this draw */
bool Clears(const Regs& regs, uint32_t count, Target* const* color, Target* depth) {
    using Mode = AmdGpu::ColorControl::OperationMode;
    for (uint32_t i = 0; i < count; ++i) {
        const auto& c = regs.color_buffers[i];
        if (!color[i] || !c.info.fast_clear || !c.CmaskAddress() || !TakeClear(c.CmaskAddress())) continue;
        const auto value = ClearColor(c);
        const DkScissor all = {0, 0, color[i]->Wide(), color[i]->High()};
        dkCmdBufSetScissors(cmd, 0, &all, 1);
        dkCmdBufClearColorFloat(cmd, i, DkColorMask_RGBA, value[0], value[1], value[2], value[3]);
        ++stats.clears;
    }
    bool only = false;
    if (depth) {
        const auto& dc = regs.depth_control;
        const uint64_t table = regs.depth_buffer.z_info.tile_surface_enable ? regs.depth_htile_data_base.GetAddress() : 0;
        const bool by_table = table && TakeClear(table), by_draw = regs.depth_render_control.depth_clear_enable && dc.depth_enable && dc.depth_write_enable;
        const bool stencil = HasStencil(regs, depth) && regs.depth_render_control.stencil_clear_enable; // as shadPS4
        if (by_table || by_draw || stencil) {
            const DkScissor all = {0, 0, depth->Wide(), depth->High()};
            dkCmdBufSetScissors(cmd, 0, &all, 1);
            dkCmdBufClearDepthStencil(cmd, by_table || by_draw, regs.depth_clear, stencil ? 0xff : 0, uint8_t(regs.stencil_clear));
            depth->last = serial;
            ++stats.clears;
        }
        only = (by_draw || stencil) && !regs.color_target_mask.raw;
    }
    const Mode mode = regs.color_control.mode;
    return mode != Mode::EliminateFastClear && mode != Mode::FmaskDecompress && !only;
}

struct Halfway { DkImage image; Place place; uint32_t width = 0, height = 0; } edges, larger; // what Edges and Easu make, for who comes after
bool Make(Halfway& b, DkImageFormat format, uint32_t width, uint32_t height) {
    if (b.width == width && b.height == height) return true;
    if (b.place.chunk) slots[slot].dead.push_back(b.place);
    b = {};
    if (!MakeImage(b.image, b.place, DkImageType_2D, format, width, height, 1, 1, SurfaceFlags)) return false;
    b.width = width, b.height = height;
    return true;
}

/* ---- Frames made between two (between.h). The ones that are shown are one frame late, as each made one comes before the second of its pair ---- */
int between_asked; // by video_between
const void* network;
size_t network_size;
LimitlessFg* maker;
bool maker_bad;
Video::Signs signs;
Video::Pace pace;
Halfway unsigned_scene; // the scene before what goes over it
uint64_t presented_at;
const DkImage* pushed; // the last one that it got
struct { const DkImage *image, *mask, *before; const float* changed; DkGpuAddr changed_at; } made; // in this frame
void CopyScene(const Target& t) { // before a draw: what is bound stays
    if (!Make(unsigned_scene, DkImageFormat_RGBA8_Unorm, t.Wide(), t.High())) return;
    DkImageView from, to;
    dkImageViewDefaults(&from, &t.image);
    dkImageViewDefaults(&to, &unsigned_scene.image);
    from.format = to.format; // as it is in the memory
    const DkImageRect all = {0, 0, 0, t.Wide(), t.High(), 1};
    WaitDraws(t.last);
    Doing(VIDEO_BETWEEN);
    dkCmdBufCopyImage(cmd, &from, &all, &to, &all, 0);
    Barrier(DkBarrier_Full, DkInvalidateFlags_Image);
    ++stats.between_copies;
}
void LookForSigns(const Regs& regs, const Target& t, const Target* depth) {
    const auto& dc = regs.depth_control;
    const bool tested = depth && dc.depth_enable;
    if (signs.Before({regs.color_buffers[0].Address(), t.width >= ScreenWidth && t.height >= ScreenHeight && t.shape == FourBytes, regs.primitive_type == AmdGpu::PrimitiveType::RectList,
                      bool(regs.blend_control[0].enable), tested && dc.depth_func != AmdGpu::CompareFunc::Always, tested && dc.depth_write_enable}))
        CopyScene(t);
}
void NoMaker() {
    if (maker) {
        dkQueueWaitIdle(queue);
        limitless_fg_destroy(maker);
    }
    maker = nullptr;
    made = {};
    pushed = nullptr;
    pace = {};
}
bool Maker() { // one for the size that the screen has now
    if (maker && limitless_fg_width(maker) == swap_width && limitless_fg_height(maker) == swap_height) return true;
    NoMaker();
    if (maker_bad) return false;
    LimitlessFgConfig config = {};
    config.device = device;
    config.width = swap_width;
    config.height = swap_height;
    config.network_pack = network;
    config.network_pack_size = network_size;
    config.ui_mask = 1;
    maker = limitless_fg_create(&config);
    maker_bad = !maker;
    if (maker_bad) Say("o gerador de quadros não começou: %s", limitless_fg_pack_status_text(limitless_fg_check_pack(network, network_size)));
    return maker;
}

} // namespace

extern "C" void video_window(void* window, uint32_t width, uint32_t height) {
    if (swapchain) {
        dkQueueWaitIdle(queue);
        dkSwapchainDestroy(swapchain);
        dkMemBlockDestroy(swap_memory);
        swapchain = nullptr;
    }
    screen_window = window;
    if (window) {
        const uint32_t count = between_asked ? MoreScreenImages : ScreenImages;
        DkImageLayoutMaker maker;
        DkImageLayout layout;
        dkImageLayoutMakerDefaults(&maker, device);
        maker.flags = DkImageFlags_UsageRender | DkImageFlags_UsagePresent | DkImageFlags_Usage2DEngine;
        maker.format = DkImageFormat_RGBA8_Unorm;
        maker.dimensions[0] = swap_width = width;
        maker.dimensions[1] = swap_height = height;
        dkImageLayoutInitialize(&layout, &maker);
        const uint32_t alignment = dkImageLayoutGetAlignment(&layout), size = (uint32_t(dkImageLayoutGetSize(&layout)) + alignment - 1) & ~(alignment - 1);
        swap_memory = Block(size * count, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image);
        DkImage const* all[MoreScreenImages];
        for (uint32_t i = 0; i < count; ++i) { dkImageInitialize(&swap_images[i], &layout, swap_memory, i * size); all[i] = &swap_images[i]; }
        DkSwapchainMaker swap_maker;
        dkSwapchainMakerDefaults(&swap_maker, device, window, all, count);
        swapchain = dkSwapchainCreate(&swap_maker);
    }
}

extern "C" int video_start(const char* shaders, void (*log)(const char*)) {
    say = log;
    folder = shaders ? shaders : "";
    if (!folder.empty()) {
        const Making making{VIDEO_CARD};
        modules.Open((folder + "/modules.pack").c_str(), VIDEO_SHADERS);
        translations.Open((folder + "/translations.pack").c_str(), Shaders::TranslatorVersion());
        stats.known_modules = unsigned(modules.Things()), stats.known_translations = unsigned(translations.Things());
        stats.known_bytes = modules.Bytes() + translations.Bytes();
    }
    DkDeviceMaker device_maker;
    dkDeviceMakerDefaults(&device_maker);
    device_maker.cbDebug = Complain;
    device = dkDeviceCreate(&device_maker);
    if (!device) return 0;
    code_memory = Block(CodeBytes, Shared | DkMemBlockFlags_Code);
    table_memory = Block(Descriptors * sizeof(DkImageDescriptor) + Samplers * sizeof(DkSamplerDescriptor), Shared);
    constant_memory = Block(4096, Shared);
    if (constant_memory) memset(dkMemBlockGetCpuAddr(constant_memory), 0, 4096);
    mark_memory = Block(16 * Marks, Shared);
    if (!mark_memory) return 0;
    DkCmdBufMaker cmd_maker;
    dkCmdBufMakerDefaults(&cmd_maker, device);
    cmd_maker.cbAddMem = MoreCommands;
    cmd = dkCmdBufCreate(&cmd_maker);
    for (Slot& s : slots) {
        s.commands = Block(CommandBytes, Shared);
        s.ring = Block(RingBytes, Shared);
        s.clocks = Block(16 * (2 * Clocks + 4), Shared); // without it, nothing is measured
        s.weights = Block(32 * MostWeighed, Shared);
        if (!s.commands || !s.ring) return 0;
    }
    queue = MakeQueue();
    Begin();
    Video::Decoded one; // the descriptor 0: where there is no texture
    one.width = one.height = one.levels = 1;
    one.data.push_back(std::vector<uint8_t>(4, 255));
    if (!MakeImage(white.image, white.place, DkImageType_2D, DkImageFormat_RGBA8_Unorm, 1, 1, 1, 1, 0)) return 0;
    Upload(white, one);
    DkImageView view;
    dkImageViewDefaults(&view, &white.image);
    Describe(view);
    probe_memory = Block(ProbeDraws * ProbeWords * 4, Shared);
    return 1;
}

extern "C" void video_draw(const uint32_t* raw, const VideoDraw* draw) {
    const struct Timed { Timed() { Spent(VIDEO_OUTSIDE); } ~Timed() { Spent(VIDEO_SETUP); } } timed;
    const Regs& regs = *reinterpret_cast<const Regs*>(raw);
    Between();
    ++stats.draws;
    if (setjmp(refused)) { ++stats.skipped; return; }
    may_refuse = true;
    struct Done { ~Done() { may_refuse = false; } } done;
    if (!draw->count || draw->count > 4u << 20) { ++stats.skipped; return; }
    Target *color[MostTargets] = {}, *depth = nullptr;
    uint32_t count = 0, width = 16384, height = 16384;
    const auto smallest = [&](const Target* t) { width = std::min(width, t->width); height = std::min(height, t->height); };
    if (regs.color_control.mode != AmdGpu::ColorControl::OperationMode::Disable)
        for (uint32_t i = 0; i < MostTargets; ++i) {
            const auto& c = regs.color_buffers[i];
            if (!c || !c.Address() || !regs.color_target_mask.GetMask(i)) continue;
            color[i] = TargetFor(c.Address(), c.Pitch(), c.Height(), FormatOf(c.GetDataFmt(), c.GetNumberFmt()), ShapeOf(c.GetDataFmt(), c.GetNumberFmt()), false);
            if (color[i]) { count = i + 1; smallest(color[i]); color[i]->mode = c.GetTileMode(); }
        }
    if (regs.depth_buffer.DepthValid() && (regs.depth_control.depth_enable || (regs.depth_control.stencil_enable && regs.depth_buffer.StencilValid()))) {
        const auto& d = regs.depth_buffer;
        depth = TargetFor(d.DepthAddress(), d.Pitch(), d.Height(), d.StencilValid() ? DkImageFormat_ZF32_X24S8 : DkImageFormat_ZF32, FourBytes, true);
        if (depth) smallest(depth);
    }
    if (!count && !depth) { ++stats.skipped; return; }
    const Target* const leader = [&] { for (const Target* t : color) if (t) return t; return static_cast<const Target*>(depth); }();
    const Size size = {float(leader->Wide()) / float(leader->width), float(leader->High()) / float(leader->height)};
    grown = leader->halves;
    if (depth && depth->halves != grown) {
        static int told;
        if (told++ < 3) Say("um desenho em superfícies de escalas diferentes: %ux%u e %ux%u", leader->Wide(), leader->High(), depth->Wide(), depth->High());
    }
    ++serial;
    fed = false;
    traced.clear();
    DkImageView views[MostTargets], depth_view;
    DkImageView const* bound[MostTargets] = {};
    uint64_t surfaces = 1;
    const auto also = [&](const Target& t, DkImageFormat format) { surfaces = Mix(Mix(Mix(surfaces, dkImageGetGpuAddr(&t.image)), uint64_t(t.width) << 32 | t.height), uint64_t(t.format) << 32 | uint64_t(format)); };
    for (uint32_t i = 0; i < count; ++i) {
        Target* t = color[i];
        if (!t) t = TargetFor(i + 1, width, height, DkImageFormat_RGBA8_Unorm, FourBytes, false); // deko3d wants none missing: nothing is written there
        if (!t) { ++stats.skipped; return; }
        dkImageViewDefaults(&views[i], &t->image);
        if (color[i]) views[i].format = FormatOf(regs.color_buffers[i].GetDataFmt(), regs.color_buffers[i].GetNumberFmt());
        bound[i] = &views[i];
        also(*t, views[i].format);
        t->last = serial;
    }
    if (depth) {
        dkImageViewDefaults(&depth_view, &depth->image);
        const auto& dc = regs.depth_control;
        if ((dc.depth_enable && dc.depth_write_enable) || dc.stencil_enable) depth->last = serial;
    }
    surfaces = Mix(surfaces, count);
    if (depth) also(*depth, DkImageFormat_None);
    if (surfaces != bound_now) { // the video card takes a while to change, even to the same ones
        if (tiles) dkCmdBufTiledCacheOp(cmd, DkTiledCacheOp_Flush);
        dkCmdBufBindRenderTargets(cmd, bound, count, depth ? &depth_view : nullptr);
        bound_now = surfaces;
        ++stats.binds;
    }
    Spent(VIDEO_SETUP);
    if (!Clears(regs, count, color, depth)) return;
    if (between_asked && color[0]) LookForSigns(regs, *color[0], depth);
    over_scene = regs.blend_control[0].enable && !(depth && regs.depth_control.depth_enable && regs.depth_control.depth_func != AmdGpu::CompareFunc::Always);

    DkPrimitive primitive;
    using P = AmdGpu::PrimitiveType;
    switch (regs.primitive_type) {
    case P::PointList: primitive = DkPrimitive_Points; break;
    case P::LineList: primitive = DkPrimitive_Lines; break;
    case P::LineStrip: primitive = DkPrimitive_LineStrip; break;
    case P::TriangleList:
    case P::RectList: primitive = DkPrimitive_Triangles; break;
    case P::TriangleFan: primitive = DkPrimitive_TriangleFan; break;
    case P::TriangleStrip: primitive = DkPrimitive_TriangleStrip; break;
    case P::QuadList: primitive = DkPrimitive_Quads; break;
    default: ++stats.skipped; return;
    }
    if (!regs.vs_program.address) { ++stats.skipped; return; }
    const uint64_t around = Around(raw);
    Ready* vertex = ShaderFor(raw, HwStage::Vertex, around);
    Ready* pixel = regs.ps_program.address ? ShaderFor(raw, HwStage::Fragment, around) : nullptr;
    if (!vertex || (regs.ps_program.address && !pixel)) { ++stats.skipped; return; }
    /* Games leave the shader of the colors on when they only draw depth, as for shadows: without it the video card does not
     * work for nothing */
    uint32_t written = 0;
    for (uint32_t i = 0; i < count; ++i) if (color[i]) written |= regs.color_target_mask.GetMask(i) & regs.color_shader_mask.GetMask(i);
    if (pixel && !written && pixel->stage.only_colors) { pixel = nullptr; ++stats.unshaded; }
    const bool rectangle = regs.primitive_type == P::RectList;
    if (rectangle && !vertex->has_corners) {
        if (!Module(Video::Corners(vertex->stage.outputs), SHADER_GEOMETRY, vertex->corners)) { ++stats.skipped; return; }
        vertex->has_corners = true;
    }
    DkShader const* shaders[3] = {&vertex->shader};
    uint32_t shader_count = 1;
    if (rectangle) shaders[shader_count++] = &vertex->corners;
    if (pixel) shaders[shader_count++] = &pixel->shader;
    dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, shaders, shader_count);
    Spent(VIDEO_PROGRAMS);

    bool clamp;
    SetViewport(regs, size, clamp);
    const DkScissor scissor = ScissorOf(regs, width, height), own = Sized(scissor, size);
    dkCmdBufSetScissors(cmd, 0, &own, 1);
    if (scale_asked != Video::Same && (primitive == DkPrimitive_Lines || primitive == DkPrimitive_LineStrip)) dkCmdBufSetLineWidth(cmd, size.y);
    SetState(regs, count, color, depth, clamp);

    Spent(VIDEO_SETUP);
    /* The first vertex and the first instance (shadPS4's GetDrawOffsets) */
    uint32_t first_vertex = regs.index_offset, first_instance = 0;
    if (vertex->fetch) {
        const auto user = vertex->stage.info->UserData();
        if (!first_vertex && vertex->fetch->vertex_offset_sgpr != -1) first_vertex = user[vertex->fetch->vertex_offset_sgpr];
        if (vertex->fetch->instance_offset_sgpr != -1) first_instance = user[vertex->fetch->instance_offset_sgpr];
    }
    const int kind = !count ? VIDEO_SHADOW : depth ? VIDEO_SCENE : width * height >= ScreenWidth * ScreenHeight * 3 / 4 ? VIDEO_LARGE : VIDEO_SMALL;
    if (!pixel && !written && Filled(regs, *draw, *vertex, depth, scissor, first_vertex, kind)) {
        ++stats.drawn;
        Trace(" prof. %#llx: limpa de uma vez, %ux%u", (unsigned long long)regs.depth_buffer.DepthAddress(), scissor.width, scissor.height);
        TraceEnd();
        return;
    }
    if (depth) stats.moved += (raw[0xa205] & 0x3800) != 0;
    const uint32_t instances = std::max(draw->instances, 1u), index_bytes = draw->count * draw->index_size;
    uint32_t vertices = draw->count;
    DkGpuAddr index_at = 0;
    if (draw->index_size) {
        if (index_bytes > RingBytes / 4 || !Readable(draw->indices, index_bytes)) { ++stats.skipped; return; }
        const bool strip = regs.enable_primitive_restart;
        const uint64_t key = Mix(Mix(Mix(2, draw->indices), index_bytes), draw->index_size | uint32_t(strip) << 8);
        index_at = PushShared(draw->indices, index_bytes);
        if (!index_at) { ++stats.skipped; return; }
        const uint32_t* known = highest.Find(key);
        if (!known) {
            const void* from = reinterpret_cast<const void*>(uintptr_t(draw->indices));
            const auto same = kept.find(Mix(Mix(0, draw->indices), index_bytes)); // the ones that stay the same are looked at once
            const bool stays = same != kept.end() && same->second.place.chunk && same->second.used == frame;
            const uint32_t kind = draw->index_size | uint32_t(strip) << 8;
            uint32_t most;
            if (stays && same->second.highest_of == kind) most = same->second.highest;
            else most = draw->index_size == 4 ? Video::Highest(static_cast<const uint32_t*>(from), draw->count, strip) : Video::Highest(static_cast<const uint16_t*>(from), draw->count, strip);
            if (stays) same->second.highest = most, same->second.highest_of = kind;
            known = &highest.Add(key, most);
        }
        vertices = std::min(*known, 0xffffffu) + 1;
    }
    Spent(VIDEO_INDICES);
    BindBuffers(*vertex, regs, DkStage_Vertex, first_instance);
    if (pixel) BindBuffers(*pixel, regs, DkStage_Fragment, first_instance);
    Spent(VIDEO_BUFFERS);
    tell_program = false;
    BindTextures(*vertex, DkStage_Vertex, color, count, depth);
    if (pixel) BindTextures(*pixel, DkStage_Fragment, color, count, depth);
    if (pixel && tell_program && tracing && !whole.empty()) {
        if (!pixel->probe_state) {
            if (pixel->stage.glsl.empty()) // it came from the card
                try { pixel->stage.glsl = Translated(regs, HwStage::Fragment).glsl; } catch (const std::exception&) {}
            const std::string copy = pixel->stage.buffers.size() < ProbeBinding ? Video::Probe(pixel->stage.glsl, ProbeBinding) : std::string();
            pixel->probe_state = !copy.empty() && Module(copy, SHADER_PIXEL, pixel->probe) ? 1 : -1;
        }
        if (pixel->probe_state == 1 && probe_memory && probed.size() < ProbeDraws) {
            shaders[shader_count - 1] = &pixel->probe;
            dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, shaders, shader_count);
            dkCmdBufBindStorageBuffer(cmd, DkStage_Fragment, ProbeBinding, dkMemBlockGetGpuAddr(probe_memory) + probed.size() * ProbeWords * 4, ProbeWords * 4);
            probed.push_back(trace_count + 1);
        } else Trace(" | sem medida");
    }
    Spent(VIDEO_TEXTURES);
    BindInputs(*vertex, regs, vertices + first_vertex, instances + first_instance);
    Spent(VIDEO_INPUTS);
    if (slots[slot].apart) Weigh({});
    Doing(kind);
    if (!Asking(Mix(Mix(Mix(vertex->name, pixel ? pixel->name : 0), draw->count), draw->indices), *vertex, pixel, draw->count, kind)) return;
    if (draw->index_size) {
        dkCmdBufSetPrimitiveRestart(cmd, regs.enable_primitive_restart, draw->index_size == 4 ? ~0u : 0xffffu);
        dkCmdBufBindIdxBuffer(cmd, draw->index_size == 4 ? DkIdxFormat_Uint32 : DkIdxFormat_Uint16, index_at);
        dkCmdBufDrawIndexed(cmd, primitive, draw->count, instances, 0, int32_t(first_vertex), first_instance);
    } else {
        dkCmdBufDraw(cmd, primitive, draw->count, instances, first_vertex, first_instance);
    }
    if (slots[slot].weighing) {
        const Ready& who = pixel ? *pixel : *vertex;
        const auto& dc = regs.depth_control;
        const bool holes = pixel && !pixel->stage.only_colors, writes = depth && dc.depth_enable && dc.depth_write_enable;
        Weigh({.shader = who.name, .bytes = who.bytes, .textures = uint8_t(who.stage.textures.size()), .kind = uint8_t(kind),
               .how = uint8_t((regs.blend_control[0].enable ? VIDEO_MIXES : 0) | (holes ? VIDEO_HOLES : 0) | (writes ? VIDEO_WRITES_DEPTH : 0) | (pixel ? 0 : VIDEO_NO_COLORS)),
               .compare = uint8_t(depth && dc.depth_enable ? uint32_t(dc.depth_func) : 8), .ms = 0, .pixels = 0, .draws = 1, .corners = float(draw->count) * float(instances) / 1000});
    }
    ++stats.drawn;
    stats.fed += fed;
    for (uint32_t i = 0; i < count; ++i) if (color[i]) ++color[i]->draws;
    if (tracing) {
        const std::string read = std::exchange(traced, {});
        const auto& vp = regs.viewports[0];
        const auto& b = regs.blend_control[0];
        for (uint32_t i = 0; i < count; ++i) if (color[i]) Trace(" em %#llx", (unsigned long long)regs.color_buffers[i].Address());
        if (depth) Trace(" prof. %#llx (conta %u, grava %u)", (unsigned long long)regs.depth_buffer.DepthAddress(), uint32_t(regs.depth_control.depth_func), uint32_t(regs.depth_control.depth_write_enable));
        Trace(", tipo %u, %u pontos x%u, cores %#x e %#x", uint32_t(regs.primitive_type), draw->count, instances, regs.color_target_mask.raw, regs.color_shader_mask.raw);
        if (b.enable) Trace(", mistura %u,%u,%u", uint32_t(b.color_src_factor), uint32_t(b.color_func), uint32_t(b.color_dst_factor));
        Trace(", janela %g%+g %g%+g %g%+g, corte %#x, lados %#x", double(vp.xoffset), double(vp.xscale), double(vp.yoffset), double(vp.yscale), double(vp.zoffset), double(vp.zscale), raw[0xa204], raw[0xa205]);
        if (raw[0xa200] & 1) Trace(", estêncil %#x (%s), conta %u, máscaras %#x", raw[0xa10b], HasStencil(regs, depth) ? "feito" : "sem lugar", uint32_t(regs.depth_control.stencil_ref_func), raw[0xa10c]);
        if (fed) Trace(" | usa o que foi calculado");
        Trace(" | entradas %u:", uint32_t(regs.num_interp));
        for (uint32_t i = 0; i < regs.num_interp && i < 32; ++i) Trace(" %x", raw[0xa191 + i]);
        if (tell_program && !whole.empty()) TellInstructions(regs);
        traced += read;
        TraceEnd();
    }
}

extern "C" void video_fill(uint64_t address, uint64_t size) {
    if (metas.size() < 4096 && size >= 64) for (auto& m : metas) if (m.first >= address && m.first < address + size) m.second = true;
}

/* What the shader writes is found later by Newest. And a surface is also cleared like this, when it fills its table. */
extern "C" void video_dispatch(const uint32_t* raw) {
    const struct Timed { Timed() { Spent(VIDEO_OUTSIDE); } ~Timed() { Spent(VIDEO_DISPATCH); } } timed;
    const Regs& regs = *reinterpret_cast<const Regs*>(raw);
    const auto& cs = regs.cs_program;
    Between();
    slots[slot].apart = true;
    ++stats.dispatches;
    if (setjmp(refused)) return;
    may_refuse = true;
    struct Done { ~Done() { may_refuse = false; } } done;
    Ready* r = cs.Address<const uint32_t*>() ? ShaderFor(raw, HwStage::Compute, Hash(raw + 0x2e07, 12)) : nullptr;
    if (!r) return;
    uint32_t groups[3] = {cs.dim_x, cs.dim_y, cs.dim_z};
    const uint32_t threads[3] = {cs.num_thread_x.full, cs.num_thread_y.full, cs.num_thread_z.full};
    if (cs.dispatch_initiator & 1 << 5) // they are threads, and not groups
        for (int i = 0; i < 3; ++i) groups[i] = (groups[i] + std::max(threads[i], 1u) - 1) / std::max(threads[i], 1u);
    static uint32_t told;
    const bool tell = told < 12;
    if (tell) ++told;
    traced.clear();
    const bool was = std::exchange(tracing, tracing || tell);
    Trace(" conta de %ux%ux%u grupos de %ux%ux%u", groups[0], groups[1], groups[2], threads[0], threads[1], threads[2]);
    for (const auto& b : r->stage.info->buffers)
        if (!b.IsSpecial()) {
            const auto v = b.GetSharp(*r->stage.info);
            if (b.is_written) video_fill(v.base_address, v.GetSize());
            Trace(", %s %#llx (%u de %u)", b.is_written ? "grava" : "lê", (unsigned long long)v.base_address, uint32_t(v.num_records), uint32_t(v.GetStride()));
            if (b.is_formatted) Trace(" formato %u número %u cores %u%u%u%u", uint32_t(v.GetDataFmt()), uint32_t(v.GetNumberFmt()), uint32_t(v.dst_sel_x), uint32_t(v.dst_sel_y), uint32_t(v.dst_sel_z), uint32_t(v.dst_sel_w));
        }
    Trace(", %zu texturas, %zu imagens", r->stage.textures.size(), r->stage.images.size());
    tracing = was;
    if (tell) Say("%s", traced.c_str() + 1);
    if (!groups[0] || !groups[1] || !groups[2] || !r->stage.images.empty()) return;
    if (computed_at != serial) { WaitComputed(); computed_at = serial; } // a draw may still be reading where it writes
    DkShader const* const shader = slots[slot].near ? &r->near : &r->shader;
    dkCmdBufBindShaders(cmd, DkStageFlag_Compute, &shader, 1);
    BindBuffers(*r, regs, DkStage_Compute, 0);
    BindTextures(*r, DkStage_Compute, nullptr, 0, nullptr);
    Doing(VIDEO_COMPUTE);
    uint64_t what = Mix(r->name, groups[0]);
    for (const auto& b : r->stage.info->buffers) if (b.is_written && !b.IsSpecial()) what = Mix(what, b.GetSharp(*r->stage.info).base_address);
    if (!Asking(what, *r, nullptr, groups[0] * groups[1] * groups[2], VIDEO_COMPUTE)) return;
    dkCmdBufDispatchCompute(cmd, groups[0], groups[1], groups[2]);
    ++stats.computed;
    TraceEnd();
}

/* ---- From the image to the screen (filter.h) ---- */
int filter_asked; // by video_filter
bool filter_bad;  // it did not work: no more of it
/* changed: only if that says so (Video::FilterVertexIf) */
static bool Pass(const std::string& glsl, const Video::FilterSizes& sizes, const DkImageView& from, const Halfway* more, const DkImage& to, uint32_t width, uint32_t height, DkGpuAddr changed = 0) {
    DkShader vertex, pixel;
    if (!Module(changed ? Video::FilterVertexIf : Video::FilterVertex, SHADER_VERTEX, vertex) || !Module(glsl, SHADER_PIXEL, pixel)) return false;
    AmdGpu::Sampler smooth{};
    smooth.clamp_x.Assign(AmdGpu::ClampMode::ClampLastTexel), smooth.clamp_y.Assign(AmdGpu::ClampMode::ClampLastTexel);
    smooth.xy_mag_filter.Assign(AmdGpu::Filter::Bilinear), smooth.xy_min_filter.Assign(AmdGpu::Filter::Bilinear);
    const uint32_t sampler = SamplerFor(smooth, false);
    DkResHandle read[2];
    for (uint32_t i = 0; i < (more ? 2u : 1u); ++i) {
        DkImageView view = from;
        if (i) dkImageViewDefaults(&view, &more->image);
        const uint32_t id = Describe(view);
        if (!id) return false;
        slots[slot].dead_descriptors.push_back(id);
        read[i] = dkMakeTextureHandle(id, sampler);
    }
    alignas(256) uint8_t numbers[256] = {};
    memcpy(numbers, &sizes, sizeof sizes);
    const DkGpuAddr at = Push(numbers, sizeof numbers);
    if (!at) return false;
    DkImageView view;
    dkImageViewDefaults(&view, &to);
    dkCmdBufBindRenderTarget(cmd, &view, nullptr);
    bound_now = 0;
    const DkViewport viewport = {0, 0, float(width), float(height), 0, 1};
    const DkViewportSwizzle order = {DkSwizzle_PositiveX, DkSwizzle_PositiveY, DkSwizzle_PositiveZ, DkSwizzle_PositiveW};
    const DkScissor all = {0, 0, width, height};
    dkCmdBufSetViewports(cmd, 0, &viewport, 1);
    dkCmdBufSetViewportSwizzles(cmd, 0, &order, 1);
    dkCmdBufSetScissors(cmd, 0, &all, 1);
    DkRasterizerState rasterizer;
    DkDepthStencilState depth;
    DkColorState colors;
    DkColorWriteState writes;
    dkRasterizerStateDefaults(&rasterizer);
    dkDepthStencilStateDefaults(&depth);
    dkColorStateDefaults(&colors);
    dkColorWriteStateDefaults(&writes);
    rasterizer.cullMode = DkFace_None;
    depth.depthTestEnable = depth.depthWriteEnable = false;
    dkCmdBufBindRasterizerState(cmd, &rasterizer);
    dkCmdBufBindDepthStencilState(cmd, &depth);
    dkCmdBufBindColorState(cmd, &colors);
    dkCmdBufBindColorWriteState(cmd, &writes);
    DkShader const* const shaders[] = {&vertex, &pixel};
    dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, shaders, 2);
    dkCmdBufBindUniformBuffer(cmd, DkStage_Fragment, 0, at, sizeof numbers);
    dkCmdBufBindTextures(cmd, DkStage_Fragment, 0, read, more ? 2 : 1);
    if (changed) dkCmdBufBindStorageBuffer(cmd, DkStage_Vertex, 0, changed, 256);
    dkCmdBufDraw(cmd, DkPrimitive_Triangles, 3, 1, 0, 0);
    Barrier(DkBarrier_Full, DkInvalidateFlags_Image);
    return true;
}
/* The image is a part of a texture. False: nothing was done, and the image has to go there in the simple way */
static bool Filter(const DkImageView& from, uint32_t texture_width, uint32_t texture_height, uint32_t wide, uint32_t high, const DkImage& to, uint32_t width, uint32_t height) {
    if (filter_asked == VIDEO_BILINEAR || filter_bad || wide > width || high > height) return false;
    const Video::FilterSizes sizes = {{float(wide) / float(width), float(high) / float(height)}, {int(wide) - 1, int(high) - 1}, {1.f / float(texture_width), 1.f / float(texture_height)}};
    bool good = true;
    if (filter_asked < VIDEO_FSR) good = Pass(filter_asked == VIDEO_SGSR ? Video::FilterSgsr : Video::FilterSharp, sizes, from, nullptr, to, width, height);
    else if (wide == width && high == height) good = Pass(Video::FilterRcas, sizes, from, nullptr, to, width, height);
    else {
        const Video::FilterSizes same = {{1, 1}, {int(width) - 1, int(height) - 1}, {1.f / float(width), 1.f / float(height)}};
        good = Make(larger, DkImageFormat_RGBA8_Unorm, width, height);
        good = good && Make(edges, DkImageFormat_RGBA16_Float, wide + 2, high + 2) && Pass(Video::FilterEdges, sizes, from, nullptr, edges.image, wide + 2, high + 2) &&
               Pass(Video::FilterEasu, sizes, from, &edges, larger.image, width, height);
        DkImageView made;
        if (good) dkImageViewDefaults(&made, &larger.image);
        good = good && Pass(Video::FilterRcas, same, made, nullptr, to, width, height);
    }
    if (!good) Say("o filtro da imagem não funcionou, e fica o simples");
    filter_bad = !good;
    return good;
}
/* What goes over the image, for a screen of 1280x720 (video_overlay) */
struct { Texture picture; uint32_t width = 0, height = 0; } overlay;
static void Over(const DkImage& image, uint32_t to_width, uint32_t to_height) {
    if (!overlay.picture.place.chunk) return;
    DkImageView from, to;
    dkImageViewDefaults(&from, &overlay.picture.image);
    dkImageViewDefaults(&to, &image);
    const uint32_t width = overlay.width * to_width / ScreenWidth, height = overlay.height * to_height / ScreenHeight;
    const DkImageRect all = {0, 0, 0, overlay.width, overlay.height, 1}, middle = {(to_width - width) / 2, (to_height - height) / 2, 0, width, height, 1};
    Barrier(DkBarrier_Full, DkInvalidateFlags_Image);
    dkCmdBufBlitImage(cmd, &from, &all, &to, &middle, DkBlitFlag_FilterLinear, 0);
    Barrier(DkBarrier_Full, DkInvalidateFlags_Image);
}
/* The surface as the screen has it, or a photo: with the size of the image, and opaque, because the PS4 does not look at the alpha of what it shows and the
 * Switch does. Without a surface, black. */
static void Show(const DkImage& image, uint32_t to_width, uint32_t to_height, const Target* surface, uint32_t width, uint32_t height, bool bgra, bool over = true) {
    DkImageView to;
    dkImageViewDefaults(&to, &image);
    if (surface) {
        DkImageView from;
        dkImageViewDefaults(&from, &surface->image);
        from.format = bgra ? DkImageFormat_BGRA8_Unorm : DkImageFormat_RGBA8_Unorm; // as it is in the memory
        const uint32_t wide = Video::Larger(std::min(width, surface->width), surface->halves), high = Video::Larger(std::min(height, surface->height), surface->halves);
        const DkImageRect all = {0, 0, 0, wide, high, 1}, screen = {0, 0, 0, to_width, to_height, 1};
        Barrier(DkBarrier_Full, DkInvalidateFlags_Image);
        if (!Filter(from, surface->Wide(), surface->High(), wide, high, image, to_width, to_height)) dkCmdBufBlitImage(cmd, &from, &all, &to, &screen, DkBlitFlag_FilterLinear, 0);
        Barrier(DkBarrier_Full, DkInvalidateFlags_Image);
    }
    const DkScissor all = {0, 0, to_width, to_height};
    dkCmdBufBindRenderTarget(cmd, &to, nullptr);
    bound_now = 0;
    dkCmdBufSetScissors(cmd, 0, &all, 1);
    dkCmdBufClearColorFloat(cmd, 0, surface ? DkColorMask_A : DkColorMask_RGBA, 0, 0, 0, 1);
    if (over) Over(image, to_width, to_height);
}
/* Where the signs are, for who makes the frames: not known, or the image for it */
static const DkImage* MaskSigns() {
    const auto found = signs.Known() ? targets.find(signs.surface) : targets.end();
    if (found == targets.end() || !found->second.place.chunk || !unsigned_scene.place.chunk) return nullptr;
    const Target& t = found->second;
    if (t.Wide() != unsigned_scene.width || t.High() != unsigned_scene.height || !(t.shape == FourBytes)) return nullptr;
    const uint32_t wide = std::min(t.Wide(), Video::Larger(ScreenWidth, t.halves)), high = std::min(t.High(), Video::Larger(ScreenHeight, t.halves));
    const uint32_t width = limitless_fg_ui_width(maker), height = limitless_fg_ui_height(maker);
    const Video::FilterSizes sizes = {{float(wide) / float(width), float(high) / float(height)}, {int(wide) - 1, int(high) - 1}, {1.f / float(t.Wide()), 1.f / float(t.High())}};
    DkImageView now;
    dkImageViewDefaults(&now, &t.image);
    now.format = DkImageFormat_RGBA8_Unorm;
    const DkImage* const mask = limitless_fg_ui_input(maker);
    return Pass(Video::FilterSigns, sizes, now, &unsigned_scene, *mask, width, height) ? mask : nullptr;
}
/* Asks the video card how different the two frames are, in `made` */
static void Compare(const DkImage& before, const DkImage& now) {
    DkShader shader;
    if (!Module(Video::FilterChange, SHADER_COMPUTE, shader)) return;
    AmdGpu::Sampler smooth{};
    smooth.clamp_x.Assign(AmdGpu::ClampMode::ClampLastTexel), smooth.clamp_y.Assign(AmdGpu::ClampMode::ClampLastTexel);
    smooth.xy_mag_filter.Assign(AmdGpu::Filter::Bilinear), smooth.xy_min_filter.Assign(AmdGpu::Filter::Bilinear);
    const uint32_t sampler = SamplerFor(smooth, false);
    DkResHandle read[2];
    for (int i = 0; i < 2; ++i) {
        DkImageView view;
        dkImageViewDefaults(&view, i ? &before : &now);
        const uint32_t id = Describe(view);
        if (!id) return;
        slots[slot].dead_descriptors.push_back(id);
        read[i] = dkMakeTextureHandle(id, sampler);
    }
    const Room room = Reserve(256);
    if (!room.cpu) return;
    memset(room.cpu, 0, 256);
    Barrier(DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_Descriptors);
    DkShader const* const one = &shader;
    dkCmdBufBindShaders(cmd, DkStageFlag_Compute, &one, 1);
    dkCmdBufBindTextures(cmd, DkStage_Compute, 0, read, 2);
    dkCmdBufBindStorageBuffer(cmd, DkStage_Compute, 0, room.gpu, 256);
    dkCmdBufDispatchCompute(cmd, 1, 1, 1);
    Barrier(DkBarrier_Full, DkInvalidateFlags_Shader | DkInvalidateFlags_L2Cache);
    slots[slot].changed = made.changed = static_cast<const float*>(room.cpu);
    made.changed_at = room.gpu;
}
/* Gives the image of the frame as the screen has it, or nullptr when who shows it has to make it; and, in `made`, the one that comes before */
static const DkImage* MakeBetween(const Target* surface, uint32_t width, uint32_t height, bool bgra) {
    const uint64_t now = Now(), length = (now - std::exchange(presented_at, now)) * 625 / 12; // ns
    made = {};
    if (!between_asked || !surface || careful || !Maker()) return nullptr;
    const bool before = pace.last;
    const auto what = pace.Frame(between_asked == VIDEO_BETWEEN_ALWAYS || tracing ? Video::Pace::Usual : length, signs.Scene()); // a photo makes its own frame late
    if (what == Video::Pace::Rest) {
        if (before) limitless_fg_reset(maker);
        pushed = nullptr;
        return nullptr;
    }
    Clock(segment);
    segment = VIDEO_BETWEEN;
    const DkImage* const image = limitless_fg_input(maker);
    Show(*image, swap_width, swap_height, surface, width, height, bgra, false);
    const DkImage* const mask = MaskSigns();
    if (limitless_fg_push_ui(maker, cmd, mask) && what == Video::Pace::Make) {
        made = {limitless_fg_generate(maker, cmd, .5f), mask, pushed, nullptr, 0};
        stats.between_made += made.image != nullptr;
    }
    BindTables(); // it has its own
    Barrier(DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_Descriptors);
    bound_now = 0;
    if (made.image && made.before) Compare(*made.before, *image);
    pushed = image;
    return image;
}
static void Put(const DkImage& ready, const DkImage& image, const DkImage* other) { // as large as the screen. other: goes there if the video card found a change of place
    DkImageView from, to;
    dkImageViewDefaults(&from, &ready);
    dkImageViewDefaults(&to, &image);
    const DkImageRect all = {0, 0, 0, swap_width, swap_height, 1};
    Barrier(DkBarrier_Full, DkInvalidateFlags_Image);
    dkCmdBufBlitImage(cmd, &from, &all, &to, &all, DkBlitFlag_FilterNearest, 0);
    if (other && made.changed_at) {
        Barrier(DkBarrier_Full, DkInvalidateFlags_Image);
        dkImageViewDefaults(&from, other);
        const Video::FilterSizes same = {{1, 1}, {int(swap_width) - 1, int(swap_height) - 1}, {1.f / float(swap_width), 1.f / float(swap_height)}};
        Pass(Video::FilterSame, same, from, nullptr, image, swap_width, swap_height, made.changed_at);
    }
    Over(image, swap_width, swap_height);
}
/* What an image of 4 bytes by pixel has, for `use`, after the video card does all that was asked */
template <typename F> static bool Look(const DkImage& image, uint32_t width, uint32_t height, F use) {
    const uint32_t bytes = width * height * 4;
    const Room room = Reserve(bytes);
    if (!room.cpu) return false;
    DkImageView view;
    dkImageViewDefaults(&view, &image);
    const DkImageRect all = {0, 0, 0, width, height, 1};
    const DkCopyBuf out = {room.gpu, 0, 0};
    Barrier(DkBarrier_Full, DkInvalidateFlags_Image);
    dkCmdBufCopyImageToBuffer(cmd, &view, &all, &out, 0);
    End();
    dkQueueWaitIdle(queue);
    use(static_cast<const uint8_t*>(room.cpu), bytes);
    Begin();
    return true;
}
static uint32_t* photo;
extern "C" void video_photo(uint32_t* pixels, const char* all) {
    photo = pixels; trace.clear(); trace_count = 0; tracing = false; whole = all ? all : "";
    told_programs.clear();
    probed.clear();
    if (all && probe_memory) memset(dkMemBlockGetCpuAddr(probe_memory), 0, ProbeDraws * ProbeWords * 4);
}
/* The image, what each surface has, and what was asked in the frame */
static void TakePhoto(uint64_t address, const Target* surface, uint32_t width, uint32_t height, bool bgra) {
    static const auto tell = [](const char* format, auto... values) { char text[1800]; snprintf(text, sizeof text, format, values...); if (say) say(text); };
    DkImage image;
    Place place;
    if (MakeImage(image, place, DkImageType_2D, DkImageFormat_RGBA8_Unorm, ScreenWidth, ScreenHeight, 1, 1, DkImageFlags_UsageRender | DkImageFlags_Usage2DEngine)) {
        Show(image, ScreenWidth, ScreenHeight, surface, width, height, bgra);
        Look(image, ScreenWidth, ScreenHeight, [&](const uint8_t* bytes, uint32_t size) { memcpy(photo, bytes, size); });
        const float changed = made.changed ? *made.changed : -1.f; // it is in the ring, where the next ones to be looked at are going to be
        constexpr size_t All = ScreenWidth * ScreenHeight;
        memset(photo + All, 0, 2 * All * 4);
        if (made.image) {
            for (int i = 0; i < 2; ++i) {
                if (i && !made.before) break;
                DkImageView from, to;
                dkImageViewDefaults(&from, i ? made.before : made.image);
                dkImageViewDefaults(&to, &image);
                const DkImageRect every = {0, 0, 0, swap_width, swap_height, 1}, all = {0, 0, 0, ScreenWidth, ScreenHeight, 1};
                Barrier(DkBarrier_Full, DkInvalidateFlags_Image);
                dkCmdBufBlitImage(cmd, &from, &every, &to, &all, DkBlitFlag_FilterLinear, 0);
                Look(image, ScreenWidth, ScreenHeight, [&](const uint8_t* bytes, uint32_t size) { memcpy(photo + (1 + i) * All, bytes, size); });
            }
            uint64_t covered = 0;
            const uint32_t wide = limitless_fg_ui_width(maker), high = limitless_fg_ui_height(maker);
            if (made.mask) Look(*made.mask, wide, high, [&](const uint8_t* bytes, uint32_t) {
                std::vector<uint8_t> all_of_it(bytes, bytes + size_t(wide) * high); // slow memory
                for (const uint8_t c : all_of_it) covered += c;
            });
            tell("quadro gerado antes deste: a interface cobre %.2f%% dele; %u cópias da cena, com %u desenhos; mudança %.3f%s", double(covered) / 2.55 / (double(wide) * high), signs.copies, signs.draws,
                 double(changed), changed > Video::FilterCut ? ": corte, e no lugar dele foi este outra vez" : "");
        }
        slots[slot].dead.push_back(place);
    }
    tell("foto do quadro %llu: a tela mostra %#llx, %ux%u%s", (unsigned long long)frame, (unsigned long long)address, width, height, surface ? "" : ", onde nada foi desenhado");
    for (auto& [where, t] : targets) {
        if (!t.place.chunk || !t.draws) continue;
        if (t.returned) tell("superfície %#llx: devolvida ao jogo; o primeiro ponto é %08x e um do meio %08x", (unsigned long long)where, t.seen[0], t.seen[1]);
        if (IsDepth(t.format) || !(t.shape == FourBytes)) { tell("superfície %#llx: %ux%u, formato %d, %llu desenhos", (unsigned long long)where, t.width, t.height, int(t.format), (unsigned long long)t.draws); continue; }
        const uint32_t wide = t.Wide(), high = t.High();
        Look(t.image, wide, high, [&](const uint8_t* bytes, uint32_t) {
            uint64_t sum[4] = {}, lit = 0, count = 0;
            std::vector<uint8_t> row(wide * 4);
            for (uint32_t y = high / 32; y < high; y += std::max(high / 16, 1u)) {
                memcpy(row.data(), bytes + size_t(y) * wide * 4, row.size()); // slow memory: a row at a time
                for (uint32_t x = 0; x < wide; ++x, ++count) {
                    for (int c = 0; c < 4; ++c) sum[c] += row[4 * x + c];
                    lit += row[4 * x] > 8 || row[4 * x + 1] > 8 || row[4 * x + 2] > 8;
                }
            }
            count = std::max<uint64_t>(count, 1);
            tell("superfície %#llx: %ux%u, feita com %ux%u, formato %d, %llu desenhos; média %u %u %u, alfa %u; %u%% não é preto", (unsigned long long)where, t.width, t.height, wide, high, int(t.format),
                 (unsigned long long)t.draws, unsigned(sum[0] / count), unsigned(sum[1] / count), unsigned(sum[2] / count), unsigned(sum[3] / count), unsigned(lit * 100 / count));
        });
    }
    const size_t last = trace_count > FirstLines ? trace_count - FirstLines : 0, kept = std::min(last, LastLines);
    for (size_t i = 0; i < std::min(trace_count, FirstLines); ++i) tell("desenho %s", trace[i].c_str());
    for (size_t i = last - kept; i < last; ++i) tell("desenho %s", trace[whole.empty() ? FirstLines + i % LastLines : FirstLines + i].c_str());
    if (!whole.empty()) {
        FILE* file = fopen(whole.c_str(), "w");
        if (file) {
            setvbuf(file, nullptr, _IOFBF, 1 << 19); // the program waits for the card, which takes as long for 1 KB as for a lot more
            for (size_t i = 0; i < trace_count && i < trace.size(); ++i) fprintf(file, "desenho %s\n", trace[i].c_str());
            if (!probed.empty()) { // what the pixel shaders got: of each input and texture coordinate, the smallest and the largest
                End();
                dkQueueWaitIdle(queue);
                Begin();
                const uint32_t* words = static_cast<const uint32_t*>(dkMemBlockGetCpuAddr(probe_memory));
                for (size_t d = 0; d < probed.size(); ++d, words += Video::ProbeWords) {
                    fprintf(file, "medida do desenho %zu:", probed[d]);
                    const auto range = [&](uint32_t i, const char* name) {
                        if (!words[2 * i]) return false;
                        fprintf(file, " %s %.4g a %.4g", name, -double(Video::ProbeValue(words[2 * i + 1])), double(Video::ProbeValue(words[2 * i])));
                        return true;
                    };
                    for (uint32_t l = 0; l < Video::ProbeInputs; ++l)
                        if (words[2 * Video::ProbeInput(l, 0)]) {
                            fprintf(file, " | entrada %u:", l);
                            for (uint32_t c = 0; c < 4; ++c) range(Video::ProbeInput(l, c), (const char*[]){"x", "y", "z", "w"}[c]);
                        }
                    for (uint32_t u = 0; u < Video::ProbeUnits; ++u)
                        if (words[2 * Video::ProbeTexture(u, 0)]) {
                            fprintf(file, " | textura %u:", u);
                            range(Video::ProbeTexture(u, 0), "s"), range(Video::ProbeTexture(u, 1), "t");
                        }
                    fputc('\n', file);
                }
            }
            fclose(file);
        }
        tell("todos os %zu desenhos do quadro: %s", trace_count, file ? whole.c_str() : "não consegui salvar");
        whole.clear();
    }
    photo = nullptr;
    tracing = false;
}
extern "C" void video_changed(uint64_t address, uint64_t size) { changes.Tell(address, size); }
/* Something was written in the program's memory in the middle of the frame: what is in the ring may be old */
extern "C" void video_written(void) { Old(); }
extern "C" void video_touched(uint64_t address, uint64_t size) { looks.Wrote(address, size); }
extern "C" void video_sent(int first) { first ? looks.Start() : looks.Distrust(); }
extern "C" void video_look(void) { looks.Work([](uint64_t address, uint64_t size) { return Readable(address, size); }); }
extern "C" void video_look_stop(void) { looks.Stop(); }

extern "C" int video_present(uint64_t address, uint32_t width, uint32_t height, int bgra) {
    const struct Timed { Timed() { Spent(VIDEO_OUTSIDE); } ~Timed() { Spent(VIDEO_SUBMIT); } } timed;
    const auto found = targets.find(address);
    const bool good = found != targets.end() && found->second.place.chunk && found->second.shape == FourBytes && !IsDepth(found->second.format);
    Tiled(false);
    AskBack();
    const DkImage* const image = MakeBetween(good ? &found->second : nullptr, width, height, bgra);
    /* The video card starts now: after the image of the screen is asked for, it waits until the screen no longer shows it */
    const auto show = [&](const DkImage* ready, bool last) {
        Clock(segment);
        Send();
        Spent(VIDEO_SUBMIT);
        if (Broken() && stats.faults < MostFaults) Recover(false);
        const int at = dkQueueAcquireImage(queue, swapchain);
        Spent(VIDEO_ACQUIRE);
        Clock(VIDEO_SCREEN);
        segment = VIDEO_COPY;
        if (ready) Put(*ready, swap_images[at], last ? nullptr : image);
        else Show(swap_images[at], swap_width, swap_height, good ? &found->second : nullptr, width, height, bgra);
        if (last) End();
        else Clock(segment), Send();
        if (Broken() && stats.faults < MostFaults) Recover(false);
        dkQueuePresentImage(queue, swapchain, at);
        video_shown(good ? Video::Larger(std::min(width, found->second.width), found->second.halves) : 0,
                    good ? Video::Larger(std::min(height, found->second.height), found->second.halves) : 0);
    };
    if (swapchain) {
        if (made.image) show(made.image, false);
        show(image, true);
    } else End();
    ++(good ? stats.presented : stats.missing);
    ++frame;
    if (careful) --careful;
    Begin();
    if (tracing) TakePhoto(address, good ? &found->second : nullptr, width, height, bgra);
    else tracing = photo; // all of the next frame
    signs.Start();
    Clean();
    return good;
}

extern "C" size_t video_read(uint64_t address, void* to, size_t size) {
    const auto found = targets.find(address);
    if (found == targets.end() || !found->second.place.chunk) return 0;
    const Target& t = found->second;
    const uint32_t bytes = t.width * t.height * 4;
    if (bytes > size || bytes > RingBytes / 4) return 0;
    DkImageView view;
    dkImageViewDefaults(&view, &t.image);
    DkImage smaller;
    if (t.halves != Video::Same) {
        Place place;
        if (!MakeImage(smaller, place, DkImageType_2D, t.format, t.width, t.height, 1, 1, SurfaceFlags)) return 0;
        slots[slot].dead.push_back(place);
        DkImageView to;
        dkImageViewDefaults(&to, &smaller);
        const DkImageRect from = {0, 0, 0, t.Wide(), t.High(), 1}, whole = {0, 0, 0, t.width, t.height, 1};
        Barrier(DkBarrier_Full, DkInvalidateFlags_Image);
        dkCmdBufBlitImage(cmd, &view, &from, &to, &whole, DkBlitFlag_FilterLinear, 0);
        dkImageViewDefaults(&view, &smaller);
    }
    const Room room = Reserve(bytes);
    if (!room.cpu) return 0;
    const DkImageRect all = {0, 0, 0, t.width, t.height, 1};
    const DkCopyBuf out = {room.gpu, 0, 0};
    Barrier(DkBarrier_Full, DkInvalidateFlags_Image);
    dkCmdBufCopyImageToBuffer(cmd, &view, &all, &out, 0);
    End();
    dkQueueWaitIdle(queue);
    memcpy(to, room.cpu, bytes);
    Begin();
    return bytes;
}

extern "C" void video_stats(VideoStats* out) {
    *out = stats;
    out->looked_ahead = looks.ahead, out->looked_here = looks.here, out->looked_late = looks.late;
}
extern "C" uint64_t video_preparing(void) { return stats.time[VIDEO_PROGRAMS] + stats.time[VIDEO_TEXTURES]; }
extern "C" void video_tiles(int always) { tiles_asked = always < VIDEO_WAYS ? always : 0; }
extern "C" void video_near(int always) { near_asked = always; }
extern "C" void video_fills(int on) { fills_asked = on; }
extern "C" void video_pieces(int always) { pieces_asked = always; }
extern "C" void video_filter(int filter) { filter_asked = filter; filter_bad = false; }
extern "C" double video_filter_time(uint64_t address, uint32_t width, uint32_t height) {
    constexpr int Times = 16;
    const auto found = targets.find(address);
    const Room room = Reserve(32);
    DkImage image;
    Place place;
    if (found == targets.end() || !found->second.place.chunk || !room.cpu || !MakeImage(image, place, DkImageType_2D, DkImageFormat_RGBA8_Unorm, width, height, 1, 1, SurfaceFlags)) return -1;
    slots[slot].dead.push_back(place);
    Tiled(false);
    const Target& t = found->second;
    Show(image, width, height, &t, t.width, t.height, false); // the shaders, and what is in between, are made here
    Barrier(DkBarrier_Full, DkInvalidateFlags_Image);
    dkCmdBufReportCounter(cmd, DkCounter_Timestamp, room.gpu);
    for (int i = 0; i < Times; ++i) Show(image, width, height, &t, t.width, t.height, false);
    dkCmdBufReportCounter(cmd, DkCounter_Timestamp, room.gpu + 16);
    End();
    dkQueueWaitIdle(queue);
    uint64_t clocks[4];
    memcpy(clocks, room.cpu, sizeof clocks);
    Begin();
    return filter_bad ? -1 : double(dkTimestampToNs(clocks[3] - clocks[1])) / 1e6 / Times;
}
extern "C" void video_between(int how, const void* pack, size_t size) {
    if (network != pack) maker_bad = false;
    network = pack, network_size = size;
    if (!pack) how = VIDEO_BETWEEN_NONE;
    if (how == between_asked) return;
    const bool other = !how != !between_asked;
    between_asked = how;
    if (!other) return;
    NoMaker();
    if (unsigned_scene.place.chunk) slots[slot].dead.push_back(unsigned_scene.place);
    unsigned_scene = {};
    signs.Start();
    if (swapchain) video_window(screen_window, swap_width, swap_height); // it has more images, or less
}
extern "C" void video_anisotropy(int most) { anisotropy_asked = uint32_t(std::clamp(most, 1, 16)); }
extern "C" void video_overlay(const uint32_t* pixels, uint32_t width, uint32_t height, uint32_t stride) {
    if (overlay.picture.place.chunk) slots[slot].dead.push_back(overlay.picture.place);
    overlay.picture.place = {};
    if (!pixels || !width || !height || !MakeImage(overlay.picture.image, overlay.picture.place, DkImageType_2D, DkImageFormat_RGBA8_Unorm, width, height, 1, 1, DkImageFlags_Usage2DEngine)) return;
    overlay.width = width;
    overlay.height = height;
    Video::Decoded one;
    one.width = width;
    one.height = height;
    one.levels = 1;
    one.data.emplace_back(size_t(width) * height * 4);
    for (uint32_t y = 0; y < height; ++y) memcpy(one.data[0].data() + size_t(y) * width * 4, pixels + size_t(y) * stride, size_t(width) * 4);
    Upload(overlay.picture, one);
}
extern "C" void video_scale(int halves, int all) { scale_asked = uint32_t(std::clamp(halves, 2, 4)); scale_all = all; }

extern "C" void video_break(void) {
    const Room room = Reserve(256);
    if (room.gpu) dkCmdBufCopyBuffer(cmd, 0x1000, room.gpu, 256);
}

extern "C" void video_stop(void) {
    looks.Quiet();
    End();
    NoMaker();
    between_asked = 0, network = nullptr, maker_bad = false, presented_at = 0;
    unsigned_scene = {};
    signs.Start();
    video_window(nullptr, 0, 0);
    dkQueueWaitIdle(queue);
    dkQueueDestroy(queue);
    commands_destroy(cmd);
    for (auto& chunk : chunks) dkMemBlockDestroy(chunk->block);
    for (Slot& s : slots) { dkMemBlockDestroy(s.commands); dkMemBlockDestroy(s.ring); if (s.clocks) dkMemBlockDestroy(s.clocks); if (s.weights) dkMemBlockDestroy(s.weights); s.clocks = s.weights = nullptr; s.weighed.clear(); for (DkMemBlock block : s.extra) dkMemBlockDestroy(block); s.extra.clear(); s.backs.clear(); s.dead.clear(); s.dead_descriptors.clear(); s.used = false; }
    for (DkMemBlock block : {code_memory, table_memory, constant_memory, mark_memory}) dkMemBlockDestroy(block);
    sent = finished = last_clock = 0;
    careful = 0;
    trail.Clear();
    avoided.clear();
    kept.clear();
    weights.clear();
    weighed_frames = 0;
    if (probe_memory) dkMemBlockDestroy(probe_memory);
    probe_memory = nullptr;
    dkDeviceDestroy(device);
    chunks.clear();
    targets.clear();
    outputs.all.clear();
    batch = 1;
    computed_at = 0;
    textures.clear();
    metas.clear();
    ready.clear();
    placed.clear();
    modules.Close();
    translations.Close();
    samplers.clear();
    for (auto& last : last_samplers) last = {};
    serial = 1;
    waited = 0;
    free_descriptors.clear();
    white = {};
    overlay = {};
    edges = larger = {};
    filter_bad = false;
    probed.clear();
    descriptor_count = sampler_count = code_used = slot = 0;
    stats = {};
    photo = nullptr;
    tracing = false;
}
