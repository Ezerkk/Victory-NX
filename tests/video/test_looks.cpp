// SPDX-License-Identifier: GPL-2.0-or-later
// Another thread looks before at what a frame will look at: the answers are the ones of who looks alone, whatever is written
// between the frames, and in the middle of them if it is told
#include <cstdio>
#include "looks.h"

static unsigned wrong;
static void check(const char* what, bool good) { if (!good) printf("conferência adiantada: %s\n", what), ++wrong; }
static uint32_t seed = 1;
static uint32_t some(uint32_t most) { return (seed = seed * 1103515245 + 12345) / 65536 % most; }

int main() {
    constexpr uint32_t Things = 300, Frames = 6000;
    struct Thing { // half are textures, half are kept. alone: what who looks alone knows
        std::vector<uint8_t> data;
        Video::Glance glance, alone;
        Video::Steady steady, steady_alone;
        Video::Looks::Ticket ticket;
        bool taken = false;
    };
    std::vector<Thing> things(Things);
    for (uint32_t i = 0; i < Things; ++i) {
        things[i].data.resize(i % 2 ? 1024 + some(20000) : 64 + some(60000));
        for (auto& byte : things[i].data) byte = uint8_t(some(256));
    }
    Video::Looks looks;
    std::atomic<uint32_t> refused{0};
    std::thread* other = nullptr;
    const auto address = [](const Thing& t) { return uint64_t(uintptr_t(t.data.data())); };
    const auto touch = [&](bool tell) {
        Thing& t = things[some(Things)];
        const uint32_t at = some(uint32_t(t.data.size())), size = std::min(1 + some(300), uint32_t(t.data.size()) - at);
        for (uint32_t i = 0; i < size; ++i) t.data[at + i] ^= 1 + some(255);
        if (tell) looks.Wrote(address(t) + at, size);
    };
    bool same = true;
    uint64_t changes = 0;
    for (uint32_t frame = 1; frame <= Frames; ++frame) {
        if (frame % 1500 == 100) other = new std::thread([&] { looks.Work([&](uint64_t, uint64_t size) { return size % 97 ? true : (++refused, false); }); });
        if (frame % 1500 == 1400) { // and the ones after it go on without the thread
            looks.Quiet();
            looks.Stop();
            other->join();
            delete std::exchange(other, nullptr);
        }
        looks.Quiet(); // only here: the test writes where the game would not write yet
        for (uint32_t i = some(3); i; --i) touch(false);
        if (frame % 7) looks.Start();
        if (frame % 50 == 3) { looks.Distrust(); touch(false); }
        const uint32_t many = frame % 40 == 5 ? 60 : frame % 5 == 0 ? some(4) : 0; // more than there is place for
        for (uint32_t i = 0; i < Things; ++i) {
            if (many && i % (Things / many) == 0) touch(true); // maybe while the other thread is there
            Thing& t = things[i];
            if (some(20) == 0) continue; // not all of them in each frame
            const uint8_t* const data = t.data.data();
            const uint32_t size = uint32_t(t.data.size());
            if (i % 2) {
                Video::Parts parts;
                looks.Get(t.ticket, &parts);
                const bool mine = t.steady.Look(data, size, frame, parts), his = t.steady_alone.Look(data, size, frame);
                same &= mine == his;
                const Video::Parts next = t.steady.Next(size, frame + 1);
                t.ticket = looks.AskParts(data, size, next.first, next.count);
                changes += !his;
            } else {
                if (!std::exchange(t.taken, true)) t.glance.Take(data, size), t.alone.Take(data, size);
                const bool mine = t.glance.Same(data, size, looks.Get(t.ticket)), his = t.alone.Same(data, size);
                same &= mine == his;
                t.ticket = looks.AskGlance(data, size, t.glance.Next());
                if (!his) t.glance.Take(data, size), t.alone.Take(data, size), ++changes;
            }
        }
    }
    check("respostas diferentes das de quem olha sozinho", same);
    check("a outra thread não ajudou", looks.ahead > 1000 && refused && changes > 1000);
    if (other) { looks.Stop(); other->join(); delete other; }

    /* What the commands wrote is not taken from the other thread; what is beside it is, while there is place to know it */
    Video::Looks one;
    std::thread thread([&] { one.Work([](uint64_t, uint64_t) { return true; }); });
    std::vector<uint8_t> memory(1 << 20, 7);
    std::vector<Video::Looks::Ticket> tickets(100);
    const auto ask = [&] { for (uint32_t i = 0; i < 100; ++i) tickets[i] = one.AskGlance(&memory[i * 8192], 4096, 0); };
    const auto known = [&] { std::vector<bool> all; for (const auto& t : tickets) all.push_back(one.Get(t)); return all; };
    const uint64_t base = uint64_t(uintptr_t(memory.data()));
    std::vector<bool> all;
    for (int tries = 0; tries < 200; ++tries) { // Get before it was looked at takes it from the other thread
        ask();
        one.Start();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        one.Wrote(base + 5 * 8192 + 4095, 1), one.Wrote(base + 6 * 8192 + 4096, 4096), one.Wrote(base + 9 * 8192 - 1, 1);
        all = known();
        if (std::count(all.begin(), all.end(), true) == 99) break;
    }
    check("só o que foi gravado é olhado de novo", std::count(all.begin(), all.end(), true) == 99 && !all[5]);
    for (int tries = 0; tries < 200; ++tries) {
        ask();
        one.Start();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        for (uint32_t i = 0; i < 80; ++i) one.Wrote(base + (i * 37 % 80) * 8192 + 100, 4);
        all = known();
        if (std::count(all.begin(), all.end(), true) == 20) break;
    }
    check("gravações demais", std::count(all.begin(), all.begin() + 80, true) == 0 && std::count(all.begin() + 80, all.end(), true) == 20);
    one.Quiet();
    one.Stop();
    thread.join();
    if (!wrong) puts("conferência adiantada: ok");
    return wrong != 0;
}
