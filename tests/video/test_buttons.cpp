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

static std::vector<uint8_t> Read(const std::vector<uint8_t>& blocks, uint32_t width, uint32_t height) {
    std::vector<uint8_t> out(size_t(width) * height * 4);
    for (uint32_t n = 0; n < blocks.size() / 16; ++n) {
        uint8_t pixels[64];
        FromBc3(blocks.data() + 16 * n, pixels);
        for (uint32_t row = 0; row < 4; ++row) memcpy(out.data() + (size_t(n / (width / 4) * 4 + row) * width + n % (width / 4) * 4) * 4, pixels + 16 * row, 16);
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
    std::vector<uint8_t> green; // the ring: what is around the buttons stays, and nothing is seen through them. At their edge, a block has both
    for (int i = 0; i < 256 * 256; ++i) for (const int c : {0, 255, 0, 255}) green.push_back(uint8_t(c));
    const auto before = ToBc3(green, 256, 256);
    auto ring = before;
    RingButtons(ring);
    const auto now = Read(ring, 256, 256);
    for (int y = 0; y < 256; ++y)
        for (int x = 0; x < 256; ++x) {
            const uint8_t* const p = now.data() + (y * 256 + x) * 4;
            const float far = std::min({std::hypot(x - 127.5f, y - 40.5f), std::hypot(x - 39.5f, y - 126.5f), std::hypot(x - 215.5f, y - 126.5f), std::hypot(x - 127.5f, y - 214.5f)});
            CHECK(p[3] == 255);
            if (far < 17) CHECK(abs(p[0] - p[1]) < 24 && abs(p[1] - p[2]) < 24);
            if (far > 30) CHECK(!memcmp(p, &green[size_t(y * 256 + x) * 4], 4));
        }
    CHECK(now[(127 * 256 + 128) * 4 + 1] == 255); // the middle
    std::vector<uint8_t> other(100, 7);
    RingButtons(other);
    CHECK(other == std::vector<uint8_t>(100, 7));
    if (argc > 2) { // the DDS of a ring, to see it with them
        FILE* file = fopen(argv[2], "rb");
        std::vector<uint8_t> start(148), data(256 * 256);
        CHECK(file && fread(start.data(), 1, 148, file) == 148 && fread(data.data(), 1, data.size(), file) == data.size());
        fclose(file);
        RingButtons(data);
        file = fopen((std::string(argv[1]) + "/anel.dds").c_str(), "wb");
        CHECK(file);
        fwrite(start.data(), 1, 148, file), fwrite(data.data(), 1, data.size(), file), fclose(file);
    }
    for (const auto& t : ButtonTextures) CHECK(ButtonOf(t.name) == t.button);
    CHECK(ButtonOf(1) == Button::None);
    printf("botões do Switch: ok\n");
}
