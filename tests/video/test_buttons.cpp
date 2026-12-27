// SPDX-License-Identifier: GPL-2.0-or-later
// The buttons of the Switch: each one is there, inside of its texture and different from the others; and BC3 has the same image.
// With a folder, they are written in it for who wants to see them
#include <cstdio>
#include <cstdlib>
#include <string>
#include "buttons.h"
#include "dds.h"
using namespace Video;
#define CHECK(x) do { if (!(x)) { printf("linha %d: %s\n", __LINE__, #x); return 1; } } while (0)

static std::vector<uint8_t> Read(const std::vector<uint8_t>& blocks, uint32_t width, uint32_t height) { // BC3, as its description says
    std::vector<uint8_t> out(size_t(width) * height * 4);
    const uint8_t* b = blocks.data();
    for (uint32_t y = 0; y < height; y += 4)
        for (uint32_t x = 0; x < width; x += 4, b += 16) {
            int alpha[8] = {b[0], b[1]}, color[4][3];
            for (int i = 2; i < 8; ++i) alpha[i] = b[0] > b[1] ? ((8 - i) * b[0] + (i - 1) * b[1]) / 7 : i < 6 ? ((6 - i) * b[0] + (i - 1) * b[1]) / 5 : i == 6 ? 0 : 255;
            for (int e = 0; e < 2; ++e) {
                const int c = b[8 + 2 * e] | b[9 + 2 * e] << 8;
                color[e][0] = (c >> 11) * 255 / 31, color[e][1] = (c >> 5 & 63) * 255 / 63, color[e][2] = (c & 31) * 255 / 31;
            }
            for (int k = 0; k < 3; ++k) color[2][k] = (2 * color[0][k] + color[1][k]) / 3, color[3][k] = (color[0][k] + 2 * color[1][k]) / 3;
            for (int i = 0; i < 16; ++i) {
                uint8_t* const to = out.data() + (size_t(y + uint32_t(i) / 4) * width + x + uint32_t(i) % 4) * 4;
                uint64_t bits = 0;
                memcpy(&bits, b + 2, 6);
                for (int k = 0; k < 3; ++k) to[k] = uint8_t(color[b[12 + i / 4] >> 2 * (i % 4) & 3][k]);
                to[3] = uint8_t(alpha[bits >> 3 * i & 7]);
            }
        }
    return out;
}
int main(int argc, char** argv) {
    std::vector<std::vector<uint8_t>> all;
    for (int i = int(Button::A); i <= int(Button::Plus); ++i) {
        const uint32_t width = Button(i) == Button::Plus ? 128 : 64, height = 64;
        const auto image = DrawButton(Button(i), width, height);
        CHECK(image.size() == width * height * 4);
        uint32_t solid = 0, white = 0;
        for (uint32_t y = 0; y < height; ++y)
            for (uint32_t x = 0; x < width; ++x) {
                const uint8_t* const p = image.data() + (y * width + x) * 4;
                if (!x || !y || x == width - 1 || y == height - 1) CHECK(!p[3]); // or it would be cut
                solid += p[3] == 255, white += p[3] == 255 && p[2] > 240;
            }
        CHECK(solid > 1200 && white > 90 && white < solid / 2);
        for (const auto& other : all) CHECK(other != image);
        all.push_back(image);
        const auto blocks = ButtonData(Button(i), width, height, true);
        CHECK(blocks.size() == width * height);
        const auto back = Read(blocks, width, height);
        double error = 0;
        for (size_t k = 0; k < image.size(); ++k) {
            if (k % 4 == 3) CHECK(abs(image[k] - back[k]) <= 20);
            if (Button(i) != Button::StickR) error += abs(image[k] - back[k]); // yellow, gray and white do not go together there: it is never in BC3
        }
        CHECK(error / double(image.size()) < 3);
        const auto plain = ButtonData(Button(i), width, height, false);
        CHECK(plain[4 * (width * 32 + width / 2)] == image[4 * (width * 32 + width / 2) + 2]);
        if (argc > 1)
            for (const bool bc3 : {false, true}) {
                DdsStart start;
                const auto& data = bc3 ? blocks : image;
                CHECK(StartDds(bc3 ? 37 : 10, width, height, uint32_t(data.size()), start));
                FILE* const file = fopen((std::string(argv[1]) + "/botao" + std::to_string(i) + (bc3 ? "b" : "a") + ".dds").c_str(), "wb");
                CHECK(file);
                fwrite(start.words, 1, start.bytes, file), fwrite(data.data(), 1, data.size(), file), fclose(file);
            }
    }
    CHECK(ButtonOf(ButtonTextures[0].name) == Button::B && ButtonOf(1) == Button::None);
    printf("botões do Switch: ok\n");
}
