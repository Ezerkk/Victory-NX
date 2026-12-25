// SPDX-License-Identifier: GPL-2.0-or-later
// video/fault.h: what is told of a video card that stopped
#include "fault.h"
#include <cstdio>

static bool bad;
static void Check(const char* what, bool good) { if (!good) std::printf("falha da placa: %s\n", what), bad = true; }
int main() {
    uint64_t address = 1;
    const uint32_t page[32] = {1, 0x1840, 0x5, 0x3f800000, 2}, method[32] = {2, 0x10, 0x12340d00, 9, 0x77, 0xb197}, late[32] = {4}, none[32] = {};
    Check("a página", Video::FaultText(page, address) == "gravação de memória que não existe, em 0x53f800000 (quem: 0x1840)" && address == 0x53f800000);
    Check("o comando", Video::FaultText(method, address) == "comando recusado, [b197:340] = 0x77 (motivo: 0x10)" && !address);
    Check("o tempo", Video::FaultText(late, address) == "demorou demais num trabalho");
    Check("nada", Video::FaultText(none, address).find("desconhecido") != std::string::npos);

    static Video::Trail trail;
    Check("vazia", !trail.Last() && trail.Missing(0, [](int, int) { return false; }).empty());
    for (uint32_t i = 0; i < 5000; ++i) trail.Add({.what = i, .vertex = i % 3, .pixel = 7, .piece = i / 1000, .count = 3, .slot = 1, .step = uint16_t(i / 100), .kind = 0, .is_new = i == 4210});
    Check("a última", trail.Last()->what == 4999);
    const auto some = trail.Missing(4, [](int slot, int step) { return slot == 1 && step < 42; });
    Check("o primeiro passo que falta", some.size() == 100 && some[0].what == 4200 && some[99].what == 4299);
    Check("tudo pronto", trail.Missing(5, [](int, int) { return false; }).empty());
    Check("as que ainda estão guardadas", trail.Missing(0, [](int, int) { return false; }).size() == 96 && trail.Missing(0, [](int, int) { return false; })[0].what == 904);
    Check("os suspeitos", Video::Suspects(some, 2) == "0000000000000001+0000000000000007 x33 (novo), 0000000000000000+0000000000000007 x34 e mais 1");
    trail.Clear();
    Check("limpa", !trail.Last());
    if (!bad) std::puts("falha da placa de vídeo, contada: ok");
    return bad;
}
