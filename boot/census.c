/* SPDX-License-Identifier: GPL-2.0-or-later
 * What the program asks of the video card, counted: shaders, surfaces, textures and kinds of draws. It is what has to be
 * known to draw all that on the Switch. Off, unless census_start is called. The places of the registers and the header
 * that comes after each shader follow video_core/amdgpu of shadPS4. */
#include "devices.h"
#include <pthread.h>
#ifdef SHADERS
#include "shaders.h"
#endif
#ifdef _WIN32
#include <direct.h>
#define mkdir(path, mode) _mkdir(path)
#else
#include <sys/stat.h>
#endif

enum { PS, VS, GS, ES, HS, LS, CS, STAGES };
static const char *const stage_names[STAGES] = {"ps", "vs", "gs", "es", "hs", "ls", "cs"};
enum { MOST_FRAME_DRAWS = 1 << 16 };

/* Things seen, each one once: some numbers that say what it is, and how many times it came */
enum { KEYS_MOST = 4 };
typedef struct { uint64_t key[KEYS_MOST], count; } Seen;
typedef struct { Seen *items; unsigned used, size; } Set;
static Set shaders, pairs, stages, primitives, colors, depths, blends, textures, formats, slots, groups, indices;
static uint64_t headless, stray, instanced, frame_draws, most_draws, all_draws, frames;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static char folder[512];
static bool on;

static Seen *find(Set *set, const uint64_t key[KEYS_MOST]) {
    uint64_t hash = 0;
    for (int i = 0; i < KEYS_MOST; ++i) hash = (hash ^ key[i]) * 0x9e3779b97f4a7c15 ^ hash >> 29;
    for (unsigned i = (unsigned)(hash >> 40) & (set->size - 1);; i = (i + 1) & (set->size - 1))
        if (!set->items[i].count || !memcmp(set->items[i].key, key, sizeof set->items[i].key)) return &set->items[i];
}
/* True: the first time */
static bool see(Set *set, uint64_t a, uint64_t b, uint64_t c, uint64_t d) {
    if (set->used * 2 >= set->size) {
        const Set old = *set;
        set->size = old.size ? old.size * 2 : 64;
        set->items = calloc(set->size, sizeof *set->items);
        if (!set->items) boot_stop("sem memória para medir");
        for (unsigned i = 0; i < old.size; ++i) if (old.items[i].count) *find(set, old.items[i].key) = old.items[i];
        free(old.items);
    }
    const uint64_t key[KEYS_MOST] = {a, b, c, d};
    Seen *item = find(set, key);
    if (item->count++) return false;
    memcpy(item->key, key, sizeof key);
    ++set->used;
    return true;
}

typedef struct { const uint32_t *code, *usage; uint32_t size, total, slot_count; uint64_t hash; } Shader;
static bool open_shader(uint64_t address, Shader *out) {
    const uint32_t *code = (const uint32_t *)(uintptr_t)address;
    if (!address || !guest_memory_has(code, 8) || code[0] != 0xbeeb03ff || code[1] > 1 << 18) { ++headless; return false; }
    const uint32_t *info = code + ((size_t)code[1] + 1) * 2;
    if (!guest_memory_has(info, 32) || memcmp(info, "OrbShdr", 7)) { ++headless; return false; }
    *out = (Shader){.code = code, .size = info[2] >> 8, .total = (uint32_t)(info - code) * 4 + 32};
    out->slot_count = info[3] >> 8 & 0xff;
    out->usage = info - (info[3] & 0xff) - out->slot_count;
    memcpy(&out->hash, info + 4, 8);
    return true;
}
static void save(int stage, const Shader *s) { /* stays with who has the game, as all that comes from it */
    char path[600];
    snprintf(path, sizeof path, "%s/%s-%016llx.bin", folder, stage_names[stage], (unsigned long long)s->hash);
    FILE *file = fopen(path, "wb");
    if (!file) return;
    fwrite(s->code, 1, s->total, file);
    fclose(file);
}

static void texture(const uint32_t t[8]) {
    const uint32_t type = t[3] >> 28;
    const uint64_t address = ((uint64_t)(t[1] & 0x3f) << 32 | t[0]) << 8;
    if (type < 8 || !guest_memory_has((const void *)(uintptr_t)address, 256)) { ++stray; return; }
    const uint64_t format = t[1] >> 20 & 0x3f, number = t[1] >> 26 & 0xf, tiling = t[3] >> 20 & 0x1f;
    const uint64_t width = (t[2] & 0x3fff) + 1, height = (t[2] >> 14 & 0x3fff) + 1, levels = (t[3] >> 16 & 0xf) + 1;
    if (see(&textures, address, format << 32 | number << 16 | tiling << 8 | type, width << 32 | height, levels))
        see(&formats, format, number, tiling, type);
}
/* The textures that the shader says it uses. The kinds of places are the ones of the "input usage slots". */
static void resources(const Shader *s, const uint32_t *user) {
    enum { RESOURCE = 0, TABLE = 0x13, TABLE_SIZE = 16, USER = 16 };
    if (!guest_memory_has(s->usage, s->slot_count * 4)) return;
    for (uint32_t i = 0; i < s->slot_count; ++i) {
        const uint32_t slot = s->usage[i], kind = slot & 0xff, start = slot >> 16 & 0xff;
        see(&slots, kind, 0, 0, 0);
        if (kind == RESOURCE && slot >> 25 & 1 && start + 8 <= USER) texture(user + start);
        if (kind != TABLE || start + 2 > USER) continue;
        const uint32_t *table = (const uint32_t *)(uintptr_t)((uint64_t)(user[start + 1] & 0xff) << 32 | user[start]);
        for (int j = 0; j < TABLE_SIZE && guest_memory_has(table + 8 * j, 32); ++j) if (table[8 * j + 3] >> 31) texture(table + 8 * j);
    }
}
/* Each shader goes through the translator the first time that it comes with the same settings around it, with the registers
 * and the memory of that moment. What comes out is NAME.glsl, beside the shader. */
#ifdef SHADERS
enum { MESSAGES = 32 };
static struct { uint64_t count, failed, bytes, time, longest; } translated;
static struct { char text[200], first[64]; unsigned count; } messages[MESSAGES];
static unsigned message_count;
static Set translations;
static uint32_t registers[SHADER_REGISTERS];
typedef struct { int stage; char *glsl, error[sizeof messages[0].text]; } Job;

int shader_can_read(uint64_t address, uint64_t size) { return guest_memory_has((const void *)(uintptr_t)address, size); }
static void work(void *argument) {
    Job *job = argument;
    job->glsl = shader_translate(registers, job->stage, job->error, sizeof job->error);
}
static void failed(const char *text, const char *name) {
    ++translated.failed;
    unsigned i = 0;
    while (i < message_count && strcmp(messages[i].text, text)) ++i;
    if (i == MESSAGES) return; /* the count of the failures still has it */
    if (i == message_count) {
        ++message_count;
        snprintf(messages[i].text, sizeof messages[i].text, "%s", text);
        snprintf(messages[i].first, sizeof messages[i].first, "%s", name);
    }
    ++messages[i].count;
}
static void translate(int stage, uint64_t hash, const uint32_t *r, const uint32_t *context, const uint32_t *uconfig) {
    uint64_t state = 0;
    if (context) { /* what goes out of the first stage and into the second one, and the formats of the surfaces */
        for (int i = 0x191; i < 0x1c6; ++i) state = (state ^ context[i]) * 0x100000001b3;
        for (int i = 0; i < 8; ++i) state = (state ^ (context[0x31c + 15 * i] & 0x1f7c)) * 0x100000001b3;
        state = ((state ^ context[0x8e]) * 0x100000001b3 ^ context[0x204]) * 0x100000001b3 ^ context[0x207];
    }
    if (!see(&translations, (uint64_t)stage, hash, state, 0)) return;
    memcpy(registers + 0x2c00, r, 0x400 * 4);
    if (context) memcpy(registers + 0xa000, context, 0x400 * 4);
    if (uconfig) memcpy(registers + 0xc000, uconfig, 0x400 * 4);
    Job job = {.stage = stage == PS ? SHADER_PIXEL : stage == VS ? SHADER_VERTEX : SHADER_COMPUTE};
    char name[64], path[600];
    snprintf(name, sizeof name, "%s-%016llx-%08x", stage_names[stage], (unsigned long long)hash, (uint32_t)(state ^ state >> 32));
    const uint64_t start = now_ns();
    const bool whole = host_try(work, &job);
    const uint64_t time = now_ns() - start;
    ++translated.count;
    translated.time += time;
    if (time > translated.longest) translated.longest = time;
    if (!whole || !job.glsl) { failed(whole ? job.error : "o tradutor quebrou", name); return; }
    translated.bytes += strlen(job.glsl);
    snprintf(path, sizeof path, "%s/%s.glsl", folder, name);
    FILE *file = fopen(path, "wb");
    if (file) { fputs(job.glsl, file); fclose(file); }
    free(job.glsl);
}
static void translation_report(void) {
    printf("medida: traduções de shaders: %llu, com erro: %llu, %llu bytes, %.1f ms cada, no máximo %.1f\n", (unsigned long long)translated.count,
           (unsigned long long)translated.failed, (unsigned long long)translated.bytes,
           translated.count ? (double)translated.time / 1e6 / (double)translated.count : 0, (double)translated.longest / 1e6);
    for (unsigned i = 0; i < message_count; ++i) printf("  %u vezes, a primeira em %s: %s\n", messages[i].count, messages[i].first, messages[i].text);
}
#else
static void translate(int stage, uint64_t hash, const uint32_t *r, const uint32_t *context, const uint32_t *uconfig) {
    (void)stage, (void)hash, (void)r, (void)context, (void)uconfig;
}
static void translation_report(void) {}
#endif

static uint64_t shader(int stage, const uint32_t *r, uint32_t low, uint32_t user) {
    Shader s;
    if (!open_shader(((uint64_t)(r[low + 1] & 0xff) << 32 | r[low]) << 8, &s)) return 0;
    if (see(&shaders, (uint64_t)stage, s.hash, s.size, 0)) save(stage, &s);
    resources(&s, r + user);
    return s.hash;
}

void census_draw(const uint32_t *r, const uint32_t *context, const uint32_t *uconfig, const DrawKind *draw) {
    if (!on) return;
    pthread_mutex_lock(&lock);
    ++frame_draws;
    ++all_draws;
    const uint32_t enabled = context[0x2d5];
    const bool hull = enabled >> 2 & 1, geometry = enabled >> 5 & 1;
    see(&stages, enabled, 0, 0, 0);
    see(&primitives, uconfig[0x242] & 0x3f, 0, 0, 0);
    see(&indices, draw->indexed ? draw->index_type & 3 : 9, draw->indirect, 0, 0);
    instanced += draw->instances > 1;
    uint64_t last = 0;
    if (hull) { shader(LS, r, 0x148, 0x14c); shader(HS, r, 0x108, 0x10c); }
    if (geometry) { shader(ES, r, 0xc8, 0xcc); last = shader(GS, r, 0x88, 0x8c); }
    const uint64_t vertex = shader(VS, r, 0x48, 0x4c);
    last ^= vertex;
    const uint32_t mask = context[0x8e] & context[0x8f];
    const uint64_t pixel = r[8] || r[9] ? shader(PS, r, 8, 12) : 0;
    if (vertex && !hull && !geometry) translate(VS, vertex, r, context, uconfig);
    if (pixel) translate(PS, pixel, r, context, uconfig);
    uint64_t targets = 0;
    const uint32_t mode = context[0x202] >> 4 & 7;
    for (uint32_t i = 0; i < 8; ++i) {
        const uint32_t *c = context + 0x318 + 15 * i;
        if (!(mask >> 4 * i & 15) || !c[0] || !mode) continue;
        const uint32_t pitch = ((c[1] & 0x7ff) + 1) * 8, height = ((c[2] & 0x3fffff) + 1) * 64 / pitch;
        const uint64_t format = c[4] >> 2 & 0x1f, number = c[4] >> 8 & 7, swap = c[4] >> 11 & 3;
        const uint64_t kind = format | number << 8 | swap << 16 | (uint64_t)(c[5] >> 12 & 7) << 24;
        see(&colors, (uint64_t)c[0] << 8, (uint64_t)pitch << 32 | height, kind, c[5] & 0x1f);
        targets = targets * 0x100000001b3 ^ kind;
        see(&blends, context[0x1e0 + i] >> 30 & 1 ? context[0x1e0 + i] : 0, mask >> 4 * i & 15, mode, 0);
    }
    if (context[0x10] & 3 && context[0x14] && context[0x200] & 6)
        see(&depths, (uint64_t)context[0x14] << 8, (uint64_t)((context[0x16] & 0x7ff) + 1) * 8 << 32 | ((context[0x16] >> 11 & 0x7ff) + 1) * 8,
            context[0x10] & 15, context[0x11] & 1);
    see(&pairs, last, pixel, targets, 0);
    pthread_mutex_unlock(&lock);
}
void census_dispatch(const uint32_t *r) {
    if (!on) return;
    pthread_mutex_lock(&lock);
    const uint64_t hash = shader(CS, r, 0x20c, 0x240);
    see(&groups, hash, (uint64_t)(r[0x207] & 0xffff) << 32 | (r[0x208] & 0xffff) << 16 | (r[0x209] & 0xffff), 0, 0);
    if (hash) translate(CS, hash, r, NULL, NULL);
    pthread_mutex_unlock(&lock);
}
void census_frame(void) {
    if (!on) return;
    pthread_mutex_lock(&lock);
    if (frame_draws > most_draws) most_draws = frame_draws;
    frame_draws = 0;
    ++frames;
    pthread_mutex_unlock(&lock);
}
void census_start(const char *to) {
    snprintf(folder, sizeof folder, "%s", to);
    mkdir(folder, 0777);
    on = true;
}

static int by_count(const void *a, const void *b) {
    const uint64_t x = ((const Seen *)a)->count, y = ((const Seen *)b)->count;
    return (x < y) - (x > y);
}
/* In order, the most common first: the set cannot be used as one after this */
static unsigned sorted(Set *set, unsigned most, const char *title) {
    qsort(set->items, set->size, sizeof *set->items, by_count);
    printf("medida: %s: %u\n", title, set->used);
    return set->used < most ? set->used : most;
}
#define ULL(value) ((unsigned long long)(value))
void census_report(void) {
    if (!on) return;
    on = false;
    uint64_t count[STAGES] = {0}, bytes[STAGES] = {0};
    for (unsigned i = 0; i < shaders.size; ++i) if (shaders.items[i].count) {
        ++count[shaders.items[i].key[0]];
        bytes[shaders.items[i].key[0]] += shaders.items[i].key[2];
    }
    printf("medida: %llu quadros, %llu desenhos, %.1f por quadro, no máximo %llu, %llu com instâncias\n", ULL(frames), ULL(all_draws),
           frames ? (double)all_draws / (double)frames : 0, ULL(most_draws), ULL(instanced));
    for (int i = 0; i < STAGES; ++i) if (count[i]) printf("medida: shaders %s: %llu, %llu bytes\n", stage_names[i], ULL(count[i]), ULL(bytes[i]));
    printf("medida: %llu usos de shader sem cabeçalho, %llu lugares de textura sem textura\n", ULL(headless), ULL(stray));
    translation_report();
    sorted(&pairs, 0, "combinações de shaders e formatos");
    sorted(&blends, 0, "modos de mistura de cores");
    for (unsigned i = 0, n = sorted(&stages, 16, "modos de estágio"); i < n; ++i)
        printf("  %#llx: %llu desenhos\n", ULL(stages.items[i].key[0]), ULL(stages.items[i].count));
    for (unsigned i = 0, n = sorted(&primitives, 32, "tipos de primitiva"); i < n; ++i)
        printf("  %llu: %llu desenhos\n", ULL(primitives.items[i].key[0]), ULL(primitives.items[i].count));
    for (unsigned i = 0, n = sorted(&indices, 16, "tipos de índice (9: sem)"); i < n; ++i)
        printf("  %llu%s: %llu desenhos\n", ULL(indices.items[i].key[0]), indices.items[i].key[1] ? " indireto" : "", ULL(indices.items[i].count));
    for (unsigned i = 0, n = sorted(&colors, 80, "superfícies de cor"); i < n; ++i) {
        const Seen *s = &colors.items[i];
        printf("  %#llx: %llux%llu, formato %llu, número %llu, ordem %llu, amostras %d, organização %llu: %llu\n", ULL(s->key[0]), ULL(s->key[1] >> 32),
               ULL(s->key[1] & 0xffffffff), ULL(s->key[2] & 0xff), ULL(s->key[2] >> 8 & 0xff), ULL(s->key[2] >> 16 & 0xff), 1 << (s->key[2] >> 24 & 7),
               ULL(s->key[3]), ULL(s->count));
    }
    for (unsigned i = 0, n = sorted(&depths, 40, "superfícies de profundidade"); i < n; ++i) {
        const Seen *s = &depths.items[i];
        printf("  %#llx: %llux%llu, formato %llu, amostras %d, estêncil %llu: %llu\n", ULL(s->key[0]), ULL(s->key[1] >> 32),
               ULL(s->key[1] & 0xffffffff), ULL(s->key[2] & 3), 1 << (s->key[2] >> 2 & 3), ULL(s->key[3]), ULL(s->count));
    }
    sorted(&textures, 0, "texturas");
    for (unsigned i = 0, n = sorted(&formats, 80, "formatos de textura"); i < n; ++i) {
        const Seen *s = &formats.items[i];
        printf("  formato %llu, número %llu, organização %llu, tipo %llu: %llu texturas\n", ULL(s->key[0]), ULL(s->key[1]), ULL(s->key[2]), ULL(s->key[3]),
               ULL(s->count));
    }
    for (unsigned i = 0, n = sorted(&slots, 64, "tipos de recurso nos shaders"); i < n; ++i)
        printf("  %#llx: %llu\n", ULL(slots.items[i].key[0]), ULL(slots.items[i].count));
    for (unsigned i = 0, n = sorted(&groups, 64, "shaders de cálculo"); i < n; ++i) {
        const Seen *s = &groups.items[i];
        printf("  %016llx: grupos de %llux%llux%llu, %llu vezes\n", ULL(s->key[0]), ULL(s->key[1] >> 32), ULL(s->key[1] >> 16 & 0xffff),
               ULL(s->key[1] & 0xffff), ULL(s->count));
    }
}
