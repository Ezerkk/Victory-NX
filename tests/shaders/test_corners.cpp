// SPDX-License-Identifier: GPL-2.0-or-later
// The shaders of a rectangle of the PS4, all the way to the code of the Switch
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include "corners.h"
#include "shaders.h"
extern "C" {
void test_shaders_start(void* memory, const uint32_t** in, uint32_t** out);
uint32_t* test_shader_draw(int pixel);
}

static void Compile(const std::string& glsl, int stage, const char* name) {
    char messages[512] = "";
    size_t size = 0;
    void* module = shader_compile(glsl.c_str(), stage, &size, messages, sizeof messages);
    if (!module || size < 512) { std::printf("%s: não compilou: %s\n%s", name, messages, glsl.c_str()); std::exit(1); }
    std::free(module);
}
int main() {
    alignas(256) static uint8_t memory[1 << 16];
    const uint32_t* in;
    uint32_t* out;
    test_shaders_start(memory, &in, &out);
    for (const uint32_t primitive : {4u, 17u}) // triangles, and rectangles
        for (const int pixel : {4, 5}) {
            uint32_t* registers = test_shader_draw(pixel);
            registers[0xc242] = primitive;
            registers[0xa204] = 1 << 19;
            registers[0xa206] = 0x43f;
            for (const int stage : {SHADER_VERTEX, SHADER_PIXEL}) {
                char error[512] = "";
                char* glsl = shader_translate(registers, stage, error, sizeof error);
                if (!glsl) { std::printf("não traduziu: %s\n", error); return 1; }
                Compile(glsl, stage, "do desenho");
                std::free(glsl);
            }
        }
    Compile(Video::Corners({}), SHADER_GEOMETRY, "quarta ponta, só a posição");
    Compile(Video::Corners({0, 1}), SHADER_GEOMETRY, "quarta ponta");
    std::puts("retângulos: ok");
}
