// SPDX-License-Identifier: GPL-2.0-or-later
// Writes one small image of each kind, whose colors are known, for ffmpeg to read them (build.sh)
#include <cstdio>
#include <string>
#include <vector>
#include "dds.h"
int main(int argc, char** argv) {
    if (argc != 2) return 1;
    // 8x4: the left half red, the right one blue. In BC1 and BC3, two colors that are the same and all the points with the first
    std::vector<uint8_t> plain, one, three;
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 8; ++x) for (const int c : {x < 4 ? 255 : 0, 0, x < 4 ? 0 : 255, 255}) plain.push_back(uint8_t(c));
    for (const uint16_t c : {uint16_t(0xf800), uint16_t(0x001f)}) {
        const uint8_t color[8] = {uint8_t(c), uint8_t(c >> 8), 0, 0, 0, 0, 0, 0}, alpha[8] = {255, 255, 0, 0, 0, 0, 0, 0};
        one.insert(one.end(), color, color + 8);
        three.insert(three.end(), alpha, alpha + 8);
        three.insert(three.end(), color, color + 8);
    }
    const struct { const char* name; uint32_t format; const std::vector<uint8_t>& data; } all[] = {{"8888", 10, plain}, {"bc1", 35, one}, {"bc3", 37, three}};
    for (const auto& a : all) {
        Video::DdsStart start;
        if (!Video::StartDds(a.format, 8, 4, uint32_t(a.data.size()), start)) return 2;
        FILE* file = fopen((std::string(argv[1]) + "/" + a.name + ".dds").c_str(), "wb");
        if (!file || fwrite(start.words, 1, start.bytes, file) != start.bytes || fwrite(a.data.data(), 1, a.data.size(), file) != a.data.size()) return 3;
        fclose(file);
    }
    Video::DdsStart start;
    return Video::StartDds(4, 8, 4, 128, start) ? 4 : 0;
}
