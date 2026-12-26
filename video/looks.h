// SPDX-License-Identifier: GPL-2.0-or-later
// To see if the program changed what the video card has a copy of (kept.h) takes a quarter of the time of who draws, almost
// all of it waiting for memory. What a frame looks at is known: the same as the one before. So another thread does it, from
// when the program sends the frame on, while the one that draws gets there. When it did not do one yet, or the commands of
// the frame wrote there, who draws looks by itself. Nobody waits. What the program itself writes there while the frame is
// being drawn is of the next one, and is seen in it.
#pragma once
#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>
#include "kept.h"

namespace Video {
class Looks {
public:
    struct Ticket { uint32_t at = 0, turn = 0; }; // turn 0: none
    uint64_t ahead = 0, here = 0, late = 0;       // how many the other one did, and did not; and frames when it was not done with the last one

    /* ---- Who draws ---- */
    Ticket AskGlance(const uint8_t* data, uint64_t size, uint32_t which) { return Ask({data, size, which, 0}, 2); }
    Ticket AskParts(const uint8_t* data, uint32_t size, uint32_t first, uint32_t count) { return count ? Ask({data, size, first, count}, count) : Ticket{}; }
    /* The program sent a frame, and wrote all that is for it: what was asked in the last one is what will be looked at in this one */
    void Start() {
        ++turn;
        wrote = 0;
        good = false;
        if (busy.load(std::memory_order_acquire)) {
            ++late;
            enough.store(true, std::memory_order_relaxed);
        } else if (batches[collecting].count) {
            {
                std::lock_guard lock(mutex);
                if (there.load(std::memory_order_relaxed) && !stopping) {
                    good = go = true;
                    working = collecting;
                    collecting ^= 1;
                    enough.store(false, std::memory_order_relaxed);
                    busy.store(true, std::memory_order_relaxed);
                }
            }
            if (good) arrived.notify_one();
        }
        batches[collecting].count = batches[collecting].words = 0;
    }
    void Distrust() { good = false; } // the program sent more for the same frame
    /* The program's memory changed after Start. When there are too many places, two become one, with what is between them */
    void Wrote(uint64_t address, uint64_t size) {
        if (!good || !size) return;
        const Range now{address, address + size};
        Range* best = nullptr;
        uint64_t least = wrote < Most ? 1 : ~0ull; // how much larger: 0 if they touch
        for (uint32_t i = 0; i < wrote; ++i) {
            Range& w = written[i];
            const uint64_t more = std::max(w.end, now.end) - std::min(w.start, now.start), both = (w.end - w.start) + size, larger = more > both ? more - both : 0;
            if (larger < least) least = larger, best = &w;
        }
        if (best) *best = {std::min(best->start, now.start), std::max(best->end, now.end)};
        else written[wrote++] = now;
    }
    /* What was asked with it, or nothing: then who draws does it */
    const uint64_t* Get(Ticket t, Parts* parts = nullptr) {
        if (!t.turn || t.turn != turn) return nullptr;
        ++here;
        if (!good) return nullptr;
        Batch& b = batches[working];
        const Asked& a = b.asked[t.at];
        const uint64_t start = uint64_t(uintptr_t(a.data)), end = start + a.size;
        for (uint32_t i = 0; i < wrote; ++i) if (written[i].start < end && start < written[i].end) return nullptr;
        uint8_t was = Free;
        if (b.state[t.at].compare_exchange_strong(was, Taken, std::memory_order_acquire) || was != Done) return nullptr;
        --here, ++ahead;
        if (parts) *parts = {&b.words_of[a.at], a.which, a.count};
        return &b.words_of[a.at];
    }
    void Quiet() { // nothing of the program's memory is looked at after this, until the next Start
        enough.store(true, std::memory_order_relaxed);
        while (busy.load(std::memory_order_acquire) && there.load()) std::this_thread::yield();
        good = false;
    }

    /* ---- The other thread: until Stop. readable: is it all memory of the program? ---- */
    template <typename F> void Work(F readable) {
        { std::lock_guard lock(mutex); there.store(true); }
        for (;;) {
            {
                std::unique_lock lock(mutex);
                arrived.wait(lock, [&] { return go || stopping; });
                if (stopping) break;
                go = false;
            }
            Batch& b = batches[working];
            for (uint32_t i = 0; i < b.count && !enough.load(std::memory_order_relaxed); ++i) {
                uint8_t was = Free;
                if (!b.state[i].compare_exchange_strong(was, Taken, std::memory_order_relaxed)) continue;
                const Asked& a = b.asked[i];
                if (!readable(uint64_t(uintptr_t(a.data)), a.size)) continue;
                uint64_t* const to = &b.words_of[a.at];
                if (!a.count) Glance::Some(a.data, a.size, a.which, to);
                else for (uint32_t k = 0; k < a.count; ++k) to[k] = Steady::PartSum(a.data, uint32_t(a.size), (a.which + k) % Steady::Count(uint32_t(a.size)));
                b.state[i].store(Done, std::memory_order_release);
            }
            busy.store(false, std::memory_order_release);
        }
        std::lock_guard lock(mutex);
        stopping = go = false;
        there.store(false);
        busy.store(false, std::memory_order_release);
    }
    void Stop() { // of a Work that someone started, or is about to
        enough.store(true, std::memory_order_relaxed);
        { std::lock_guard lock(mutex); stopping = true; }
        arrived.notify_all();
    }

private:
    enum : uint8_t { Free, Taken, Done };
    static constexpr uint32_t Jobs = 8192, Words = 32768, Most = 32;
    struct Asked { const uint8_t* data; uint64_t size; uint32_t which, count, at = 0; }; // count 0: a Glance. at: of the first word
    struct Batch {
        std::unique_ptr<Asked[]> asked{new Asked[Jobs]};
        std::unique_ptr<std::atomic<uint8_t>[]> state{new std::atomic<uint8_t>[Jobs]};
        std::unique_ptr<uint64_t[]> words_of{new uint64_t[Words]};
        uint32_t count = 0, words = 0;
    } batches[2];
    Ticket Ask(Asked a, uint32_t words) {
        Batch& b = batches[collecting];
        if (!there.load(std::memory_order_relaxed) || b.count == Jobs || words > Words - b.words) return {};
        a.at = b.words;
        b.words += words;
        b.asked[b.count] = a;
        b.state[b.count].store(Free, std::memory_order_relaxed);
        return {b.count++, turn + 1};
    }
    struct Range { uint64_t start, end; } written[Most];
    uint32_t wrote = 0, turn = 0, collecting = 0;
    bool good = false; // the batch of `working` is of this frame
    uint32_t working = 1;
    std::atomic<bool> busy{false}, enough{false}, there{false};
    std::mutex mutex;
    std::condition_variable arrived;
    bool go = false, stopping = false;
};
} // namespace Video
