// SPDX-License-Identifier: GPL-2.0-or-later
// The description of a computation, word by word, as the video card reads it
#include "launch.h"
#include <cstdio>
#include <iterator>

int main() {
    Video::Program p = {Video::Program::Magic, 5, 9, 0x01234567, 5, 0x1230, 21, 0, 0x130, 2048, {128, 2, 3}, 0x40, 0x10, 0x20, 0x800, 2, {}};
    int bad = 0;
    const auto same = [&](const char* what, uint64_t got, uint64_t wanted) { if (got != wanted) { printf("%s: %llx, esperado %llx\n", what, (unsigned long long)got, (unsigned long long)wanted); bad = 1; } };
    same("cabe", p.Fits(), 1);
    Video::Job job(p, {7, 5, 4});
    job.Uniform(0, 0x5412345600, 256);
    job.Uniform(5, 0x5400000100, 0x10000);
    job.Uniform(6, 0x5400000200, 512); // without a place in the description
    job.Storage(3, 0x5411111110, 1234);
    job.Lives(0x5499999900);
    static const struct { int word; uint32_t value; } words[] = {
        {6, 0x40}, {8, 0x1230}, {11, 1u << 26}, {12, 7}, {13, 0x40005}, {17, 0x40}, {18, 0x800017}, {19, 0x30002}, {20, 0x60000087},
        {29, 0x99999a00}, {30, 768u << 15 | 0x54}, {31, 0x23456700}, {32, 0x200u << 15 | 1}, {33, 0x12345600}, {34, 256u << 15 | 0x54},
        {43, 0x100}, {44, 0x80000054}, {45, 2u << 27 | 0x10}, {46, 21u << 24 | 0x20}, {47, 0x800}};
    size_t next = 0;
    for (int i = 0; i < 64; ++i) {
        const bool listed = next < std::size(words) && words[next].word == i;
        char what[24];
        snprintf(what, sizeof what, "palavra %d", i);
        same(what, job.card[i], listed ? words[next].value : 0);
        next += listed;
    }
    same("grupos", job.numbers.groups[2], 4);
    same("bloco sem lugar", job.numbers.uniforms[6], 0x5400000200);
    same("dados", job.numbers.storages[3].at + job.numbers.storages[3].size, 0x5411111110 + 1234);
    same("onde ficam os dados", reinterpret_cast<const char*>(&job.numbers.storages[3]) - reinterpret_cast<const char*>(&job), 256 + 160 + 160 + 48);
    const Video::Launch launch(0x5499999900);
    same("onde está", launch.words[1], 0x54999999);
    p.scratch = 2049;
    same("não cabe", p.Fits(), 0);
    printf("começo dos cálculos: %s\n", bad ? "ERRO" : "ok");
    return bad;
}
