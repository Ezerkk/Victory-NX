// SPDX-License-Identifier: GPL-2.0-or-later
// What shaders/constants.h does to the shaders that MEDIR left in a folder, for compile.sh to compile them with and without
// it. Says only numbers. convert FROM TO (another folder, that exists)
#include "constants.h"
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>

int main(int count, char** arguments) {
    if (count != 3 || !std::filesystem::is_directory(arguments[2]) || std::filesystem::equivalent(arguments[1], arguments[2])) {
        std::puts("uso: convert PASTA OUTRA-PASTA");
        return 2;
    }
    unsigned files = 0, changed = 0, blocks = 0, kept = 0;
    for (const auto& entry : std::filesystem::directory_iterator(arguments[1])) {
        const std::string name = entry.path().filename().string();
        if (entry.path().extension() != ".glsl" || (name.compare(0, 3, "vs-") && name.compare(0, 3, "ps-"))) continue;
        std::ifstream in(entry.path(), std::ios::binary);
        const std::string before((std::istreambuf_iterator<char>(in)), {});
        std::vector<int> storage, constants;
        std::string after = Shaders::WithConstants(before, storage, constants);
        if (name[0] == 'p') for (size_t at; (at = after.find("precise ")) != std::string::npos;) after.erase(at, 8);
        for (size_t at = 0; (at = after.find("std430) ", at)) != std::string::npos; ++at) ++kept;
        ++files;
        changed += !constants.empty();
        blocks += unsigned(constants.size());
        if (!(std::ofstream(std::filesystem::path(arguments[2]) / name, std::ios::binary) << after)) { std::puts("não gravou"); return 1; }
    }
    std::printf("shaders: %u, com constantes %u; blocos de constantes %u, buffers que ficaram %u\n", files, changed, blocks, kept);
    return files == 0;
}
