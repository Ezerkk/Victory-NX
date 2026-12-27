// SPDX-License-Identifier: GPL-2.0-or-later
// The start of a DDS file, for a texture as Decode (texture.h) gives it: its first level comes right after this. For who has to look
// at one that the program uses. The layout is the public one of Microsoft (DDS_HEADER and DDS_HEADER_DXT10).
#pragma once
#include <cstdint>
#include <cstring>

namespace Video {

struct DdsStart { uint32_t words[37], bytes; }; // how many of them are of the file
/* format: the number of the PS4's DataFormat. False: one that this does not write */
inline bool StartDds(uint32_t format, uint32_t width, uint32_t height, uint32_t bytes, DdsStart& out) {
    uint32_t dxgi;
    switch (format) {
    case 10: dxgi = 0; break;  // 8_8_8_8: R, G, B, A
    case 35: dxgi = 71; break; // BC1
    case 36: dxgi = 74; break;
    case 37: dxgi = 77; break; // BC3
    case 38: dxgi = 80; break;
    case 39: dxgi = 83; break;
    case 41: dxgi = 98; break; // BC7
    default: return false;
    }
    const bool block = format != 10;
    memset(&out, 0, sizeof out);
    uint32_t* const w = out.words;
    w[0] = 0x20534444;                         // "DDS "
    w[1] = 124;
    w[2] = 0x1007 | (block ? 0x80000 : 8);     // caps, height, width, pixel format, and the size of everything or of a row
    w[3] = height;
    w[4] = width;
    w[5] = block ? bytes : width * 4;
    w[7] = 1;                                  // levels
    w[19] = 32;
    w[27] = 0x1000;                            // a texture
    out.bytes = block ? 148 : 128;
    if (!block) {                              // where each color is: some readers change the order of the code for this
        w[20] = 0x41;
        w[22] = 32;
        for (int i = 0; i < 4; ++i) w[23 + i] = 0xffu << 8 * i;
        return true;
    }
    w[20] = 4;                                 // the format is a code
    w[21] = 0x30315844;                        // "DX10"
    w[32] = dxgi;
    w[33] = 3;                                 // 2D
    w[35] = 1;
    return true;
}

} // namespace Video
