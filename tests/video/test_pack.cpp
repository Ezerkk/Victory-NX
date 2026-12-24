// SPDX-License-Identifier: GPL-2.0-or-later
// What goes to the file of video/pack.h comes back, also after the program ended in the middle of writing. pack FILE
#include <cstdio>
#include <string>
#include "pack.h"

static unsigned wrong;
static void check(const char* what, bool good) { if (!good) printf("arquivo único: %s\n", what), ++wrong; }
static std::vector<uint8_t> thing(unsigned i) { // of 1 to 5000 bytes
    std::vector<uint8_t> data(1 + i * 977 % 5000);
    for (size_t k = 0; k < data.size(); ++k) data[k] = uint8_t(i * 31 + k * 7 + (k >> 8));
    return data;
}
static bool all(const Video::Pack& pack, unsigned count) {
    for (unsigned i = 0; i < count; ++i) if (pack.Read(i / 2, i % 2) != thing(i)) return false; // two of each number
    return pack.Things() == count && !pack.Count(count) && pack.Read(count).empty();
}
static long size(const char* path) { FILE* f = fopen(path, "rb"); fseek(f, 0, SEEK_END); const long all = ftell(f); fclose(f); return all; }
static void change(const char* path, long at, const char* text, size_t bytes) { FILE* f = fopen(path, "r+b"); fseek(f, at, SEEK_SET); fwrite(text, 1, bytes, f); fclose(f); }

int main(int, char** arguments) {
    const char* const path = arguments[1];
    remove(path);
    Video::Pack pack;
    const auto add = [&](unsigned from, unsigned to) { bool good = true; for (unsigned i = from; i < to; ++i) { const auto d = thing(i); good &= pack.Add(i / 2, d.data(), d.size()); } return good; };
    check("sem arquivo", !pack.Add(1, "a", 1) && pack.Read(1).empty());
    check("sem lugar", !pack.Open((std::string(path) + "/nada/aqui").c_str(), 1) && !pack.Add(1, "a", 1));
    check("novo", pack.Open(path, 7) && !pack.Things() && add(0, 100) && all(pack, 100));
    check("de novo", pack.Open(path, 7) && all(pack, 100) && add(100, 200) && all(pack, 200));
    pack.Close();
    const long whole = size(path);
    { FILE* f = fopen(path, "rb"); std::vector<char> part(size_t(whole) - 100); check("cópia", fread(part.data(), 1, part.size(), f) == part.size()); fclose(f); f = fopen(path, "wb"); fwrite(part.data(), 1, part.size(), f); fclose(f); }
    check("cortado", pack.Open(path, 7) && all(pack, 199) && add(199, 200) && all(pack, 200)); // the last one goes over what was cut
    pack.Close();
    check("mesmo tamanho", size(path) == whole);
    change(path, 16 + 24, "\xff", 1); // inside the first one
    check("estragado", pack.Open(path, 7) && pack.Things() == 199 && pack.Count(0) == 1 && pack.Read(0) == thing(1) && pack.Read(99, 1) == thing(199));
    change(path, whole - 1, "\xff\xff", 1);
    check("mudou depois", pack.Read(99, 1).empty() && pack.Read(99) == thing(198));
    check("outra versão", pack.Open(path, 8) && !pack.Things() && !pack.Count(1) && add(0, 10) && pack.Open(path, 8) && all(pack, 10));
    pack.Close();
    change(path, 0, "nada", 4);
    check("não é ele", pack.Open(path, 8) && !pack.Things());
    pack.Close();
    remove(path);
    if (!wrong) puts("arquivo único: ok");
    return int(wrong);
}
