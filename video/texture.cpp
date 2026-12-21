// SPDX-License-Identifier: GPL-2.0-or-later
// The textures of the PS4, from its memory to rows of pixels: there they are in small tiles, shared between the parts of
// the memory. Adapted from switch/gpulib/shim/gow3_texture.cpp of OlympusPort, by KaueSantosOFC, which follows shadPS4's
// tiling.comp and ImageInfo::UpdateSize.
#include "texture.h"
#include <algorithm>
#include <bit>
#include <cstring>
#include <tuple>
#include "shaders.h"
#include "video_core/amdgpu/resource.h"
#include "video_core/amdgpu/tiling.h"
#include "video_core/texture_cache/tile.h"
#include "video.h"
namespace Video {
namespace {

using AmdGpu::ArrayMode;
using AmdGpu::DataFormat;
using AmdGpu::NumberFormat;
constexpr uint32_t LargestSide = 4096;


/* ------------------------------------------------------------------------------------------
 * GCN addressing (tiling.comp)
 * ---------------------------------------------------------------------------------------- */

constexpr uint32_t MicroTileW = 8, MicroTileH = 8, PipeInterleaveBits = 8;

struct Tiling {
    uint32_t bpp;       /* bits per element (texel, or 4x4 block) */
    uint32_t micro_mode, thickness;
    bool macro;
    ArrayMode array_mode;
    uint32_t pipe_config, bank_width, bank_height, num_banks, num_bank_bits, tile_split, aspect;
    uint32_t num_pipes, num_pipe_bits, bank_swizzle;
};

inline uint32_t Bit(uint32_t v, uint32_t b) { return (v >> b) & 1; }

uint32_t PixelIndexInMicroTile(const Tiling& t, uint32_t x, uint32_t y, uint32_t z) {
    uint32_t p[9] = {};
    const uint32_t x0 = Bit(x, 0), x1 = Bit(x, 1), x2 = Bit(x, 2), y0 = Bit(y, 0), y1 = Bit(y, 1),
                   y2 = Bit(y, 2), z0 = Bit(z, 0), z1 = Bit(z, 1), z2 = Bit(z, 2);
    if (t.micro_mode == 0) { /* display */
        switch (t.bpp) {
        case 8: p[0] = x0, p[1] = x1, p[2] = x2, p[3] = y1, p[4] = y0, p[5] = y2; break;
        case 16: p[0] = x0, p[1] = x1, p[2] = x2, p[3] = y0, p[4] = y1, p[5] = y2; break;
        case 32: p[0] = x0, p[1] = x1, p[2] = y0, p[3] = x2, p[4] = y1, p[5] = y2; break;
        case 64: p[0] = x0, p[1] = y0, p[2] = x1, p[3] = x2, p[4] = y1, p[5] = y2; break;
        default: p[0] = y0, p[1] = x0, p[2] = x1, p[3] = x2, p[4] = y1, p[5] = y2; break;
        }
    } else if (t.micro_mode != 4) { /* thin, depth (rotated: not on the PS4) */
        p[0] = x0, p[1] = y0, p[2] = x1, p[3] = y1, p[4] = x2, p[5] = y2;
    } else { /* thick */
        if (t.bpp == 8 || t.bpp == 16) p[0] = x0, p[1] = y0, p[2] = x1, p[3] = y1, p[4] = z0, p[5] = z1;
        else if (t.bpp == 32) p[0] = x0, p[1] = y0, p[2] = x1, p[3] = z0, p[4] = y1, p[5] = z1;
        else p[0] = x0, p[1] = y0, p[2] = z0, p[3] = x1, p[4] = y1, p[5] = z1;
        p[6] = x2, p[7] = y2;
        if (t.thickness == 8) p[8] = z2;
    }
    uint32_t n = 0;
    for (int i = 0; i < 9; i++) n |= p[i] << i;
    return n;
}

uint32_t MicroTiledAddr(const Tiling& t, uint32_t x, uint32_t y, uint32_t slice, uint32_t pitch, uint32_t height) {
    const uint32_t tile_bytes = MicroTileW * MicroTileH * t.thickness * t.bpp / 8;
    const uint32_t slice_bytes = (pitch * height * t.thickness * t.bpp + 7) / 8;
    const uint32_t tiles_per_row = pitch / MicroTileW;
    const uint32_t slice_offset = (slice / t.thickness) * slice_bytes;
    const uint32_t tile_offset = ((y / MicroTileH) * tiles_per_row + x / MicroTileW) * tile_bytes;
    const uint32_t pixel = PixelIndexInMicroTile(t, x, y, slice);
    return slice_offset + tile_offset + pixel * t.bpp / 8;
}

bool Is3D(ArrayMode m) {
    return m == ArrayMode::Array3DTiledThin1 || m == ArrayMode::Array3DTiledThick || m == ArrayMode::Array3DTiledXThick;
}
bool Is2D(ArrayMode m) {
    return m == ArrayMode::Array2DTiledThin1 || m == ArrayMode::Array2DTiledThick || m == ArrayMode::Array2DTiledXThick;
}

uint32_t PipeFromCoord(const Tiling& t, uint32_t x, uint32_t y, uint32_t slice) {
    const uint32_t tx = x / MicroTileW, ty = y / MicroTileH;
    const uint32_t x3 = Bit(tx, 0), x4 = Bit(tx, 1), x5 = Bit(tx, 2), y3 = Bit(ty, 0), y4 = Bit(ty, 1), y5 = Bit(ty, 2);
    uint32_t p0 = 0, p1 = 0, p2 = 0;
    if (t.pipe_config == 0) {
        p0 = x3 ^ y3;
    } else if (t.pipe_config == 10) { /* P8_32x32_8x16 */
        p0 = x4 ^ y3 ^ x5, p1 = x3 ^ y4, p2 = x5 ^ y5;
    } else if (t.pipe_config == 12) { /* P8_32x32_16x16 */
        p0 = x3 ^ y3 ^ x4, p1 = x4 ^ y4, p2 = x5 ^ y5;
    }
    uint32_t pipe = p0 | (p1 << 1) | (p2 << 2);
    uint32_t swizzle = 0;
    if (Is3D(t.array_mode)) swizzle += std::max(1u, t.num_pipes / 2 - 1) * (slice / t.thickness);
    swizzle &= t.num_pipes - 1;
    return pipe ^ swizzle;
}

uint32_t BankFromCoord(const Tiling& t, uint32_t x, uint32_t y, uint32_t slice, uint32_t split_slice) {
    const uint32_t tx = x / MicroTileW / (t.bank_width * t.num_pipes), ty = y / MicroTileH / t.bank_height;
    const uint32_t x3 = Bit(tx, 0), x4 = Bit(tx, 1), x5 = Bit(tx, 2), x6 = Bit(tx, 3);
    const uint32_t y3 = Bit(ty, 0), y4 = Bit(ty, 1), y5 = Bit(ty, 2), y6 = Bit(ty, 3);
    uint32_t b0 = 0, b1 = 0, b2 = 0, b3 = 0;
    if (t.num_banks == 16) b0 = x3 ^ y6, b1 = x4 ^ y5 ^ y6, b2 = x5 ^ y4, b3 = x6 ^ y3;
    else if (t.num_banks == 8) b0 = x3 ^ y5, b1 = x4 ^ y4 ^ y5, b2 = x5 ^ y3;
    else if (t.num_banks == 4) b0 = x3 ^ y4, b1 = x4 ^ y3;
    else if (t.num_banks == 2) b0 = x3 ^ y3;
    uint32_t bank = b0 | (b1 << 1) | (b2 << 2) | (b3 << 3);
    uint32_t slice_rot = 0, split_rot = 0;
    if (Is2D(t.array_mode)) slice_rot = (t.num_banks / 2 - 1) * (slice / t.thickness);
    else if (Is3D(t.array_mode)) slice_rot = std::max(1u, t.num_pipes / 2 - 1) * (slice / t.thickness) / t.num_pipes;
    if (t.array_mode == ArrayMode::Array2DTiledThin1 || t.array_mode == ArrayMode::Array3DTiledThin1 ||
        t.array_mode == ArrayMode::ArrayPrt2DTiledThin1 || t.array_mode == ArrayMode::ArrayPrt3DTiledThin1)
        split_rot = (t.num_banks / 2 + 1) * split_slice;
    bank ^= t.bank_swizzle + slice_rot;
    bank ^= split_rot;
    return bank & (t.num_banks - 1);
}

uint32_t MacroTiledAddr(const Tiling& t, uint32_t x, uint32_t y, uint32_t slice, uint32_t pitch, uint32_t height) {
    const uint32_t micro_bytes_full = MicroTileW * MicroTileH * t.thickness * t.bpp / 8;
    uint32_t element = PixelIndexInMicroTile(t, x, y, slice) * t.bpp / 8;
    uint32_t micro_bytes = micro_bytes_full, slices_per_tile = 1, split_slice = 0;
    if (micro_bytes_full > t.tile_split && t.thickness == 1) {
        slices_per_tile = micro_bytes_full / t.tile_split;
        split_slice = element / t.tile_split;
        element %= t.tile_split;
        micro_bytes = t.tile_split;
    }
    const uint32_t mt_pitch = MicroTileW * t.bank_width * t.num_pipes * t.aspect;
    const uint32_t mt_height = MicroTileH * t.bank_height * t.num_banks / t.aspect;
    const uint32_t mt_bytes = micro_bytes * (mt_pitch / MicroTileW) * (mt_height / MicroTileH) / (t.num_pipes * t.num_banks);
    const uint32_t mt_per_row = pitch / mt_pitch;
    const uint32_t mt_offset = ((y / mt_height) * mt_per_row + x / mt_pitch) * mt_bytes;
    const uint32_t slice_bytes = mt_per_row * (height / mt_height) * mt_bytes;
    const uint32_t slice_offset = slice_bytes * (split_slice + slices_per_tile * (slice / t.thickness));
    const uint32_t tile_row = (y / MicroTileH) % t.bank_height;
    const uint32_t tile_col = ((x / MicroTileW) / t.num_pipes) % t.bank_width;
    const uint32_t tile_offset = (tile_row * t.bank_width + tile_col) * micro_bytes;
    const uint32_t total = slice_offset + mt_offset + element + tile_offset;
    if (AmdGpu::IsPrt(t.array_mode)) {
        x %= mt_pitch;
        y %= mt_height;
    }
    const uint32_t pipe = PipeFromCoord(t, x, y, slice);
    const uint32_t bank = BankFromCoord(t, x, y, slice, split_slice);
    const uint32_t interleave = total & ((1u << PipeInterleaveBits) - 1);
    const uint32_t rest = total >> PipeInterleaveBits;
    return interleave | (pipe << PipeInterleaveBits) | (bank << (PipeInterleaveBits + t.num_pipe_bits)) |
           (rest << (PipeInterleaveBits + t.num_pipe_bits + t.num_bank_bits));
}

Tiling TilingOf(AmdGpu::TileMode mode, uint32_t bits, uint32_t swizzle) {
    Tiling t{};
    t.array_mode = AmdGpu::GetArrayMode(mode);
    t.bpp = bits;
    t.micro_mode = uint32_t(AmdGpu::GetMicroTileMode(mode));
    t.thickness = AmdGpu::GetMicroTileThickness(t.array_mode);
    t.macro = AmdGpu::IsMacroTiled(t.array_mode);
    if (t.macro) {
        const auto mtm = AmdGpu::CalculateMacrotileMode(mode, bits, 1);
        t.pipe_config = uint32_t(AmdGpu::GetPipeConfig(mode));
        t.bank_width = AmdGpu::GetBankWidth(mtm);
        t.bank_height = AmdGpu::GetBankHeight(mtm);
        t.num_banks = AmdGpu::GetNumBanks(mtm);
        t.num_bank_bits = std::bit_width(t.num_banks) - 1;
        t.tile_split = AmdGpu::CalculateTileSplit(mode, t.array_mode, AmdGpu::MicroTileMode(t.micro_mode), bits);
        t.aspect = AmdGpu::GetMacrotileAspect(mtm);
        t.num_pipes = AmdGpu::GetPipeCount(AmdGpu::PipeConfig(t.pipe_config));
        t.num_pipe_bits = std::bit_width(t.num_pipes) - 1;
        t.bank_swizzle = swizzle;
    }
    return t;
}

} // namespace

bool Store(uint64_t address, AmdGpu::TileMode mode, uint32_t bits, uint32_t pitch, uint32_t height, uint32_t swizzle, uint32_t columns, uint32_t lines, const uint8_t* rows) {
    const ArrayMode array = AmdGpu::GetArrayMode(mode);
    const bool linear = array == ArrayMode::ArrayLinearAligned || array == ArrayMode::ArrayLinearGeneral;
    const uint32_t bytes = bits / 8;
    if (!bytes || columns > pitch || lines > height) return false;
    const Tiling t = linear ? Tiling{} : TilingOf(mode, bits, swizzle);
    uint64_t size = uint64_t(pitch) * height * bytes;
    if (!linear) {
        std::tuple<uint32_t, uint32_t, size_t> sizes;
        if (t.macro) sizes = VideoCore::ImageSizeMacroTiled(pitch, height, t.thickness, bits, 1, mode, 0, false);
        else sizes = VideoCore::ImageSizeMicroTiled(pitch, height, t.thickness, bits, 1);
        pitch = std::get<0>(sizes), height = std::get<1>(sizes), size = std::get<2>(sizes);
    }
    if (!shader_can_read(address, size)) return false;
    uint8_t* to = reinterpret_cast<uint8_t*>(uintptr_t(address));
    for (uint32_t y = 0; y < lines; ++y, rows += size_t(columns) * bytes) {
        if (linear) { std::memcpy(to + uint64_t(y) * pitch * bytes, rows, size_t(columns) * bytes); continue; }
        for (uint32_t x = 0; x < columns; ++x)
            std::memcpy(to + (t.macro ? MacroTiledAddr(t, x, y, 0, pitch, height) : MicroTiledAddr(t, x, y, 0, pitch, height)), rows + size_t(x) * bytes, bytes);
    }
    return true;
}

bool Decode(const AmdGpu::Image& image, bool layered, uint32_t max_dim, Decoded& out) {
    const DataFormat dfmt = image.GetDataFmt();
    const NumberFormat nfmt = image.GetNumberFmt();
    const uint32_t width = uint32_t(image.width) + 1, height = uint32_t(image.height) + 1;
    const bool volume = image.GetType() == AmdGpu::ImageType::Color3D;
    const uint32_t depth = volume ? uint32_t(image.depth) + 1 : 1;
    const uint32_t layers = volume ? 1 : image.NumLayers();
    const uint32_t levels = std::max(1u, image.NumLevels());

    /* Layout of the guest mip chain (ImageInfo::UpdateSize) */
    const bool block = AmdGpu::IsBlockCoded(dfmt);
    const uint32_t bits = AmdGpu::NumBitsPerBlock(dfmt);
    const AmdGpu::TileMode tile_mode = image.GetTileMode();
    const ArrayMode array_mode = AmdGpu::GetArrayMode(tile_mode);
    if (array_mode == ArrayMode::ArrayLinearGeneral || !bits) return false;
    struct Mip {
        uint32_t pitch, height; /* in elements */
        uint64_t offset, size;
    };
    std::vector<Mip> mips(levels);
    uint64_t total = 0;
    const uint32_t thickness = AmdGpu::GetMicroTileThickness(array_mode);
    for (uint32_t m = 0; m < levels; m++) {
        uint32_t w = image.Pitch() >> m, h = height >> m;
        if (block) w = (w + 3) / 4, h = (h + 3) / 4;
        w = std::max(w, 1u), h = std::max(h, 1u);
        uint32_t d = std::max(depth >> m, 1u);
        if (image.pow2pad) w = std::bit_ceil(w), h = std::bit_ceil(h), d = std::bit_ceil(d);
        std::tuple<uint32_t, uint32_t, size_t> sz;
        if (array_mode == ArrayMode::ArrayLinearAligned) {
            sz = VideoCore::ImageSizeLinearAligned(w, h, bits, 1);
        } else {
            d += (-d) & (thickness - 1);
            if (AmdGpu::IsMacroTiled(array_mode)) {
                if (block) return false; /* shadPS4 asserts this never happens */
                sz = VideoCore::ImageSizeMacroTiled(w, h, thickness, bits, 1, tile_mode, m, false);
            } else {
                sz = VideoCore::ImageSizeMicroTiled(w, h, thickness, bits, 1);
            }
        }
        mips[m] = {std::get<0>(sz), std::get<1>(sz), total, uint64_t(std::get<2>(sz)) * d * layers};
        total += mips[m].size;
    }
    if (!shader_can_read(image.Address(), total)) return false;

    /* First level to load: the largest that fits max_dim */
    uint32_t first = std::min<uint32_t>(image.base_level, levels - 1);
    while (first + 1 < levels && std::max(width >> first, height >> first) > max_dim) first++;
    const uint32_t load = levels - first;
    out.width = std::max(width >> first, 1u);
    out.height = std::max(height >> first, 1u);
    out.slices = volume ? std::max(depth >> first, 1u) : layers;
    if (std::max(out.width, out.height) > LargestSide) return false;

    const Tiling t = TilingOf(tile_mode, bits, image.GetBankSwizzle());
    const bool linear = array_mode == ArrayMode::ArrayLinearAligned;
    const uint32_t elem = bits / 8;
    out.dfmt = dfmt;
    out.nfmt = nfmt;
    out.block = block;
    out.elem = elem;
    out.volume = volume;
    out.levels = load;
    out.scale = float(out.width) / float(width);
    out.span = total;
    out.data.resize(load);

    const uint8_t* src = reinterpret_cast<const uint8_t*>(uintptr_t(image.Address()));
    for (uint32_t i = 0; i < load; i++) {
        const uint32_t m = first + i;
        const Mip& mip = mips[m];
        const uint32_t mw = std::max(width >> m, 1u), mh = std::max(height >> m, 1u);
        const uint32_t ew = block ? (mw + 3) / 4 : mw, eh = block ? (mh + 3) / 4 : mh;
        const uint32_t slices = volume ? std::max(depth >> m, 1u) : layers;
        const uint32_t out_slices = layered ? slices : 1;
        std::vector<uint8_t>& linear_data = out.data[i];
        linear_data.resize(size_t(ew) * eh * out_slices * elem);
        for (uint32_t s = 0; s < out_slices; s++) {
            if (linear) { /* rows as they are */
                for (uint32_t y = 0; y < eh; y++)
                    std::memcpy(&linear_data[(size_t(s) * eh + y) * ew * elem],
                                src + mip.offset + (uint64_t(s) * mip.height + y) * mip.pitch * elem, size_t(ew) * elem);
                continue;
            }
            for (uint32_t y = 0; y < eh; y++) {
                for (uint32_t x = 0; x < ew; x++) {
                    const uint64_t at = mip.offset + (t.macro ? MacroTiledAddr(t, x, y, s, mip.pitch, mip.height)
                                                              : MicroTiledAddr(t, x, y, s, mip.pitch, mip.height));
                    std::memcpy(&linear_data[((size_t(s) * eh + y) * ew + x) * elem], src + at, elem);
                }
            }
        }
    }
    if (Widened(dfmt)) { /* the first color is in the lowest bits, and deko3d has other orders, or not these at all */
        static const uint8_t sizes[4][4] = {{4, 4, 4, 4}, {5, 6, 5, 0}, {5, 5, 5, 1}, {1, 5, 5, 5}}; // of X, Y, Z and W
        const uint8_t* bits = sizes[dfmt == DataFormat::Format4_4_4_4 ? 0 : dfmt == DataFormat::Format5_6_5 ? 1 : dfmt == DataFormat::Format1_5_5_5 ? 2 : 3];
        for (auto& level : out.data) {
            std::vector<uint8_t> wide(level.size() * 2);
            for (size_t i = 0; i + 1 < level.size(); i += 2) {
                uint32_t pixel = level[i] | level[i + 1] << 8;
                for (int c = 0; c < 4; ++c) {
                    const uint32_t most = (1u << bits[c]) - 1, value = pixel & most;
                    wide[2 * i + c] = bits[c] ? uint8_t((value * 255 + most / 2) / most) : 255; // as the card makes it a number from 0 to 1
                    pixel >>= bits[c];
                }
            }
            level = std::move(wide);
        }
        out.dfmt = DataFormat::Format8_8_8_8;
        out.elem = 4;
    }
    return true;
}

} // namespace Video

extern "C" size_t texture_level(const uint32_t words[8], unsigned level, void* to, size_t size) {
    Video::Decoded image;
    if (!Video::Decode(*reinterpret_cast<const AmdGpu::Image*>(words), true, ~0u, image) || level >= image.levels) return 0;
    const auto& data = image.data[level];
    if (data.size() <= size) std::memcpy(to, data.data(), data.size());
    return data.size();
}
extern "C" int texture_store(const uint32_t words[8], const void* rows) {
    const auto& image = *reinterpret_cast<const AmdGpu::Image*>(words);
    return Video::Store(image.Address(), image.GetTileMode(), AmdGpu::NumBitsPerBlock(image.GetDataFmt()), image.Pitch(), uint32_t(image.height) + 1, image.GetBankSwizzle(),
                        uint32_t(image.width) + 1, uint32_t(image.height) + 1, static_cast<const uint8_t*>(rows));
}
