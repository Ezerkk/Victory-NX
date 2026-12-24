// SPDX-License-Identifier: GPL-2.0-or-later
// Many small things in one file of the card, each one with a number: to open hundreds of files takes seconds. New ones go to
// the end. One that was not written to its end, or that changed, is as if it was not there.
#pragma once
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include <vector>
#include <fcntl.h>
#include <unistd.h>
#ifdef _WIN32
#include <io.h>
#define fsync _commit
#elif !defined O_BINARY
#define O_BINARY 0
#endif

namespace Video {
class Pack {
public:
    ~Pack() { Close(); }
    /* What was made by another version is forgotten. false: there is no place for it, and nothing is kept */
    bool Open(const char* path, uint64_t version) {
        Close();
        file = open(path, O_RDWR | O_CREAT | O_BINARY, 0666);
        if (file < 0) return false;
        const Start wanted{Magic, version};
        const off_t size = lseek(file, 0, SEEK_END);
        if (size >= off_t(sizeof wanted) && size < off_t(Most))
            if (uint8_t* all = static_cast<uint8_t*>(malloc(size_t(size)))) {
                if (ReadAt(0, all, size_t(size)) && !memcmp(all, &wanted, sizeof wanted)) Look(all, size_t(size));
                free(all);
            }
        if (end) return true;
        close(file);
        file = open(path, O_RDWR | O_CREAT | O_TRUNC | O_BINARY, 0666);
        if (!WriteAt(0, &wanted, sizeof wanted)) { Close(); return false; }
        end = sizeof wanted;
        return true;
    }
    void Close() {
        if (file >= 0) { Settle(); close(file); }
        file = -1, end = 0, count = 0, dirty = false;
        places.clear();
    }
    size_t Count(uint64_t key) const { const auto it = places.find(key); return it == places.end() ? 0 : it->second.size(); }
    /* The one `which` of this number, from the oldest. Nothing: the card does not have it any more */
    std::vector<uint8_t> Read(uint64_t key, size_t which = 0) const {
        std::vector<uint8_t> data;
        if (which >= Count(key)) return data;
        const Place place = places.at(key)[which];
        data.resize(place.size);
        if (!ReadAt(place.at, data.data(), data.size()) || Sum(key, data.data(), data.size()) != place.sum) data.clear();
        return data;
    }
    bool Add(uint64_t key, const void* data, size_t size) {
        if (file < 0 || !size || end + sizeof(Head) + size > Most) return false;
        const Head head{Magic, uint32_t(size), key, Sum(key, data, size)};
        std::vector<uint8_t> both(sizeof head + size); // at once: the card takes as long for a little
        memcpy(both.data(), &head, sizeof head);
        memcpy(both.data() + sizeof head, data, size);
        if (!WriteAt(end, both.data(), both.size())) return false;
        places[key].push_back({end + sizeof head, uint32_t(size), head.sum});
        end += both.size();
        dirty = true;
        ++count;
        return true;
    }
    /* The card may keep what was written for later: the program may end at any time */
    void Settle() { if (dirty) fsync(file); dirty = false; }
    size_t Things() const { return count; }
    uint64_t Bytes() const { return end; }

private:
    static constexpr uint64_t Magic = 0x4b434150, Most = 256 << 20; // "PACK"
    struct Start { uint64_t magic, version; };
    struct Head { uint32_t magic, size; uint64_t key, sum; };
    struct Place { uint64_t at; uint32_t size; uint64_t sum; };
    static uint64_t Sum(uint64_t key, const void* data, size_t size) {
        const auto mix = [](uint64_t hash, uint64_t value) { return (hash ^ value) * 0x100000001b3 ^ hash >> 31; };
        const uint8_t* bytes = static_cast<const uint8_t*>(data);
        uint64_t hash = mix(key + 1, size), word;
        for (; size >= 8; size -= 8, bytes += 8) { memcpy(&word, bytes, 8); hash = mix(hash, word); }
        for (; size; --size) hash = mix(hash, *bytes++);
        return hash;
    }
    void Look(const uint8_t* all, size_t size) {
        end = sizeof(Start);
        for (Head head; end + sizeof head <= size; end += sizeof head + head.size) {
            memcpy(&head, all + end, sizeof head);
            if (head.magic != Magic || !head.size || head.size > size - end - sizeof head) break; // the next one goes here
            if (Sum(head.key, all + end + sizeof head, head.size) != head.sum) continue;
            places[head.key].push_back({end + sizeof head, head.size, head.sum});
            ++count;
        }
    }
    bool ReadAt(uint64_t at, uint8_t* to, size_t size) const {
        if (file < 0 || lseek(file, off_t(at), SEEK_SET) != off_t(at)) return false;
        while (size) {
            const auto got = read(file, to, unsigned(size));
            if (got <= 0) return false;
            to += got, size -= size_t(got);
        }
        return true;
    }
    bool WriteAt(uint64_t at, const void* data, size_t size) const {
        return file >= 0 && lseek(file, off_t(at), SEEK_SET) == off_t(at) && write(file, data, unsigned(size)) == decltype(write(0, data, 0))(size);
    }
    int file = -1;
    bool dirty = false;
    uint64_t end = 0;
    size_t count = 0;
    std::unordered_map<uint64_t, std::vector<Place>> places;
};
} // namespace Video
