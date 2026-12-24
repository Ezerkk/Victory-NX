// SPDX-License-Identifier: GPL-2.0-or-later
// A texture of the PS4 as rows of pixels
#pragma once
#include <cstdint>
#include <vector>
#include "video_core/amdgpu/pixel_format.h"
#include "video_core/amdgpu/tiling.h"

namespace AmdGpu {
struct Image;
}

namespace Video {

struct Decoded {
    AmdGpu::DataFormat dfmt{};
    AmdGpu::NumberFormat nfmt{};
    uint32_t width = 0, height = 0; // of the first level here
    uint32_t slices = 1;            // of an array, or the depth of a volume
    uint32_t levels = 0;
    uint32_t elem = 0;              // bytes of a pixel, or of a block of 4x4
    bool block = false, volume = false;
    float scale = 1.f;              // the size here / the size there, when the first levels are left out
    uint64_t span = 0;              // bytes of all that in the PS4's memory
    std::vector<std::vector<uint8_t>> data; // of each level: slice after slice, rows without gaps
};

// layered: every slice, and not only the first. The levels with a side above max_dim are left out, if there are smaller ones.
// False: an unknown organization, or memory that is not there.
bool Decode(const AmdGpu::Image& image, bool layered, uint32_t max_dim, Decoded& out);

// Pixels of 16 bits that Decode makes 8_8_8_8, with X, Y, Z and W in order (X in the lowest bits there)
inline bool Widened(AmdGpu::DataFormat f) {
    using DF = AmdGpu::DataFormat;
    return f == DF::Format4_4_4_4 || f == DF::Format5_6_5 || f == DF::Format1_5_5_5 || f == DF::Format5_5_5_1;
}

// A sampler may ask for textures that do not say so to be read as sRGB. These ones the video card can read that way, and the
// shader has nothing to do: the translator (shaders/patches/degamma.patch) and draw.cpp both ask here.
inline bool CardDegammas(AmdGpu::DataFormat d, AmdGpu::NumberFormat n) {
    using DF = AmdGpu::DataFormat;
    return n == AmdGpu::NumberFormat::Unorm &&
           (d == DF::Format8_8_8_8 || d == DF::FormatBc1 || d == DF::FormatBc2 || d == DF::FormatBc3 || d == DF::FormatBc7 || Widened(d));
}

// Rows of pixels to where the PS4 would have them. bits: of a pixel.
bool Store(uint64_t address, AmdGpu::TileMode mode, uint32_t bits, uint32_t pitch, uint32_t height, uint32_t swizzle, uint32_t columns, uint32_t lines, const uint8_t* rows);

} // namespace Video
