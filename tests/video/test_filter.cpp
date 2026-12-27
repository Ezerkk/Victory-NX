// SPDX-License-Identifier: GPL-2.0-or-later
// The shaders of video/filter.h, through the compiler that goes in the program; and written for who wants to see them
#include <cstdio>
#include <cstdlib>
#include "filter.h"
#include "shaders.h"

int main(int count, char** arguments) {
    const struct { const char* name; const std::string& glsl; int stage; } all[] = {
        {"vertices", Video::FilterVertex, SHADER_VERTEX}, {"edges", Video::FilterEdges, SHADER_PIXEL}, {"easu", Video::FilterEasu, SHADER_PIXEL},
        {"rcas", Video::FilterRcas, SHADER_PIXEL}, {"sharp", Video::FilterSharp, SHADER_PIXEL}, {"sgsr", Video::FilterSgsr, SHADER_PIXEL}, {"signs", Video::FilterSigns, SHADER_PIXEL},
        {"change", Video::FilterChange, SHADER_COMPUTE}, {"vertices_if", Video::FilterVertexIf, SHADER_VERTEX}, {"same", Video::FilterSame, SHADER_PIXEL}};
    for (const auto& one : all) {
        char messages[1000] = "";
        size_t size = 0;
        void* module = shader_compile(one.glsl.c_str(), one.stage, &size, messages, sizeof messages);
        if (!module || size < 512) { printf("filtro: %s não compilou: %s\n", one.name, messages); return 1; }
        free(module);
        if (count < 2) continue;
        FILE* file = fopen((std::string(arguments[1]) + "/" + one.name + ".glsl").c_str(), "wb");
        if (!file || fwrite(one.glsl.data(), 1, one.glsl.size(), file) != one.glsl.size() || fclose(file)) return 1;
        printf("filtro: %s, %zu bytes\n", one.name, size);
    }
    puts("filtro da imagem: ok");
}
