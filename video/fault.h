// SPDX-License-Identifier: GPL-2.0-or-later
// When the video card stops: what it says of it, and what it was doing. A program that goes on asking is closed, and the
// library that is not for debugging does not tell why. The meaning of the words is the one that deko3d (zlib, fincs) and
// OlympusPort give them; the trail of what was asked, up to where it was done, is also an idea of OlympusPort.
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace Video {
/* The NvError of the channel: its kind and 31 words. address: where a page was missing, or 0 */
inline std::string FaultText(const uint32_t words[32], uint64_t& address) {
    char text[200];
    address = 0;
    switch (words[0]) {
    case 1:
        address = uint64_t(words[2]) << 32 | words[3];
        std::snprintf(text, sizeof text, "%s de memória que não existe, em %#llx (quem: %#x)", words[4] == 2 ? "gravação" : "leitura", (unsigned long long)address, words[1]);
        break;
    case 2: std::snprintf(text, sizeof text, "comando recusado, [%04x:%03x] = %#x (motivo: %#x)", words[5], (words[2] & 0xffff) / 4, words[4], words[1]); break;
    case 3: return "lista de comandos recusada";
    case 4: return "demorou demais num trabalho";
    default: std::snprintf(text, sizeof text, "motivo desconhecido (%u: %#x %#x %#x %#x)", words[0], words[1], words[2], words[3], words[4]);
    }
    return text;
}
/* A draw or a computation that was asked: which one, its two shaders, and where it went */
struct Asked {
    uint64_t what = 0, vertex = 0, pixel = 0, piece = 0;
    uint32_t count = 0;
    uint16_t slot = 0, step = 0; // the clock of the video card that comes after it
    uint8_t kind = 0;
    bool is_new = false;         // one of its shaders is
};
class Trail {
public:
    void Add(const Asked& one) { all[next++ % all.size()] = one; }
    const Asked* Last() const { return next ? &all[(next - 1) % all.size()] : nullptr; }
    void Clear() { next = 0; }
    /* What was asked after the piece `done`, and whose clock did not come: only the ones of the first step that is missing */
    template <typename F> std::vector<Asked> Missing(uint64_t done, F came) const {
        std::vector<Asked> found;
        for (uint64_t i = next > all.size() ? next - all.size() : 0; i < next; ++i) {
            const Asked& one = all[i % all.size()];
            if (one.piece < done || came(one.slot, one.step)) continue;
            if (!found.empty() && (one.slot != found[0].slot || one.step != found[0].step)) break;
            found.push_back(one);
        }
        return found;
    }

private:
    std::array<Asked, 4096> all;
    uint64_t next = 0;
};
/* The shaders of these, each pair once: first the new ones, and then the last that were asked */
inline std::string Suspects(const std::vector<Asked>& some, size_t most) {
    struct Pair { Asked one; unsigned times; };
    std::vector<Pair> pairs;
    for (auto it = some.rbegin(); it != some.rend(); ++it) {
        const auto same = std::find_if(pairs.begin(), pairs.end(), [&](const Pair& p) { return p.one.vertex == it->vertex && p.one.pixel == it->pixel; });
        if (same == pairs.end()) pairs.push_back({*it, 1});
        else ++same->times, same->one.is_new |= it->is_new;
    }
    std::stable_sort(pairs.begin(), pairs.end(), [](const Pair& a, const Pair& b) { return a.one.is_new > b.one.is_new; });
    std::string text;
    for (size_t i = 0; i < pairs.size() && i < most; ++i) {
        char one[80];
        std::snprintf(one, sizeof one, "%s%016llx+%016llx x%u%s", i ? ", " : "", (unsigned long long)pairs[i].one.vertex, (unsigned long long)pairs[i].one.pixel, pairs[i].times, pairs[i].one.is_new ? " (novo)" : "");
        text += one;
    }
    if (pairs.size() > most) text += " e mais " + std::to_string(pairs.size() - most);
    return text;
}
} // namespace Video
