/* SPDX-License-Identifier: GPL-2.0-or-later
 * Between the video card of the program (boot/gpu.c) and who draws (video/draw.cpp), which only takes one thread at a time.
 * It starts with the first draw, and the window comes when there is something to show (boot/switch/main.c). */
#include "../boot.h"
#include "../drawing.h"
#include "../options.h"
#include "fps_shared.h"
#include "speed.h"
#include "video.h"
#include "shaders.h"
#include "../../external/limitlessnx/include/limitless/fg.h"
#include <malloc.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>
#include <sys/stat.h>

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static enum { NEVER, WORKS, FAILS } state;
static bool something;
static _Atomic uint64_t frames;
/* What was asked by who has the menu, which does not wait for who draws */
static pthread_mutex_t asked_lock = PTHREAD_MUTEX_INITIALIZER;
static struct { int halves, anisotropy, filter; bool between, options, menu; uint32_t *pixels, width, height; } asked = {.halves = 2, .anisotropy = 1, .filter = VIDEO_BILINEAR, .options = true};
void drawing_options(int lines, int anisotropy, int filter, bool between) {
    pthread_mutex_lock(&asked_lock);
    asked.halves = lines / 360, asked.anisotropy = anisotropy, asked.filter = (const int[FILTERS]){[FILTER_SHARP] = VIDEO_SHARP, [FILTER_SGSR] = VIDEO_SGSR, [FILTER_FSR] = VIDEO_FSR}[filter];
    asked.between = between;
    asked.options = true;
    pthread_mutex_unlock(&asked_lock);
}
void drawing_menu(const uint32_t *pixels, uint32_t width, uint32_t height, uint32_t stride) {
    uint32_t *copy = pixels ? malloc((size_t)width * height * 4) : NULL;
    for (uint32_t y = 0; copy && y < height; ++y) memcpy(copy + (size_t)y * width, pixels + (size_t)y * stride, (size_t)width * 4);
    pthread_mutex_lock(&asked_lock);
    free(asked.pixels);
    asked.pixels = copy, asked.width = width, asked.height = height;
    asked.menu = true;
    pthread_mutex_unlock(&asked_lock);
}
/* The frames between two of the program need what each person makes of their own copy of Lossless Scaling (video/frames/build.sh) */
static void use_between(bool on) {
    static void *pack; /* once it is there it stays */
    static size_t size;
    if (on && !pack) {
        FILE *file = fopen("sdmc:/switch/victory-nx/limitlessnx-network.pack", "rb");
        if (!file) puts("quadros gerados: falta o limitlessnx-network.pack na pasta do programa");
        else {
            fseek(file, 0, SEEK_END);
            size = (size_t)ftell(file);
            rewind(file);
            pack = memalign(256, (size + 255) & ~(size_t)255);
            const bool whole = pack && fread(pack, 1, size, file) == size;
            fclose(file);
            const LimitlessFgPackStatus status = whole ? limitless_fg_check_pack(pack, size) : LimitlessFgPack_Missing;
            if (status != LimitlessFgPack_Ok) {
                printf("quadros gerados: o limitlessnx-network.pack não serve: %s\n", limitless_fg_pack_status_text(status));
                free(pack);
                pack = NULL;
            }
        }
    }
    video_between(on && pack ? VIDEO_BETWEEN_PACED : VIDEO_BETWEEN_NONE, pack, size);
}
static void take_asked(void) { /* with the lock of who draws, between two frames */
    pthread_mutex_lock(&asked_lock);
    if (asked.options) {
        video_scale(asked.halves, 0);
        video_anisotropy(asked.anisotropy);
        video_filter(asked.filter);
        use_between(asked.between);
    }
    if (asked.menu) {
        video_overlay(asked.pixels, asked.width, asked.height, asked.width);
        free(asked.pixels);
        asked.pixels = NULL;
    }
    asked.options = asked.menu = false;
    pthread_mutex_unlock(&asked_lock);
}
static void say(const char *text) { printf("desenho: %s\n", text); }
static bool enter(void) { /* with the lock, if it is true */
    pthread_mutex_lock(&lock);
    if (state == NEVER) {
        mkdir("sdmc:/switch/victory-nx/shaders", 0777);
        state = video_start("sdmc:/switch/victory-nx/shaders", say) ? WORKS : FAILS;
        if (state == WORKS) take_asked();
        puts(state == WORKS ? "desenho: a placa de vídeo está pronta" : "desenho: a placa de vídeo não começou");
    }
    if (state == WORKS) return true;
    pthread_mutex_unlock(&lock);
    return false;
}

int shader_can_read(uint64_t address, uint64_t size) { return guest_memory_has((const void *)(uintptr_t)address, size); }
int video_returns(uint64_t address) { return guest_memory_cached((const void *)(uintptr_t)address); }
void video_reads(uint64_t address, uint32_t size) {
    ahead_read(address, size);
    guest_memory_card_reads(address, size, false);
}
void video_shown(uint32_t width, uint32_t height) { fps_shown(width, height); }
/* A frame that needs many shaders and textures that are not ready keeps the last image in the screen, for seconds when a fight
 * begins: until it ends, the processor goes in the mode for loading. A frame of a fight takes some 7 ms of this */
enum { LONG_MS = 100 };
static uint64_t prepared; /* when the frame began */
static bool loading;
static void hurry(void) { /* with the lock, after a draw */
    if (loading || armTicksToNs(video_preparing() - prepared) < LONG_MS * 1000000ull) return;
    loading = true;
    speed_load(true);
}
static void calm(void) { /* with the lock, before the video card has the whole frame */
    if (loading) speed_load(false);
    loading = false;
}
void drawing_draw(const uint32_t *registers, uint32_t count, uint32_t instances, uint32_t index_size, uint64_t indices) {
    if (!enter()) return;
    video_draw(registers, &(VideoDraw){count, instances, index_size, indices});
    hurry();
    pthread_mutex_unlock(&lock);
}
void drawing_dispatch(const uint32_t *registers) {
    if (!enter()) return;
    video_dispatch(registers);
    pthread_mutex_unlock(&lock);
}
void drawing_fill(uint64_t address, uint64_t size) {
    if (!enter()) return;
    video_fill(address, size);
    pthread_mutex_unlock(&lock);
}
/* The frame after the one that sees the question is the one of the image */
static _Atomic(uint32_t *) photo;
static atomic_int photo_step;
static char photo_all[120];
void drawing_photo(uint32_t *to, const char *all) {
    snprintf(photo_all, sizeof photo_all, "%s", all ? all : "");
    atomic_store(&photo, to);
    atomic_store(&photo_step, 1);
}
bool drawing_photo_done(void) { return atomic_load(&photo_step) == 4; }
static void photo_frame(void) { /* with the lock, before each frame is shown */
    const int step = atomic_load(&photo_step);
    if (step == 1) video_photo(atomic_load(&photo), *photo_all ? photo_all : NULL);
    if (step >= 1 && step <= 2) atomic_store(&photo_step, step + 1);
}
/* As it was at the end of the last frame: in a heavy scene who draws never leaves its own lock for long enough */
static pthread_mutex_t ended_lock = PTHREAD_MUTEX_INITIALIZER;
static VideoStats ended;
void drawing_present(const void *surface, uint32_t width, uint32_t height, bool bgra) {
    if (!enter()) return;
    calm();
    photo_frame();
    const bool last = atomic_load(&photo_step) == 3;
    if (video_present((uintptr_t)surface, width, height, bgra) && !something) {
        something = true;
        puts("desenho: primeiro quadro com imagem");
    }
    prepared = video_preparing();
    take_asked();
    atomic_fetch_add(&frames, 1);
    pthread_mutex_lock(&ended_lock);
    video_stats(&ended);
    pthread_mutex_unlock(&ended_lock);
    if (last) atomic_store(&photo_step, 4);
    pthread_mutex_unlock(&lock);
}
void drawing_changed(uint64_t address, uint64_t size) { video_changed(address, size); }
void drawing_written(void) {
    if (state != WORKS) return;
    pthread_mutex_lock(&lock);
    video_written();
    pthread_mutex_unlock(&lock);
}
/* Only of the thread that runs the commands, as looks.h wants, and without what the lock is for */
void drawing_touched(uint64_t address, uint64_t size) { video_touched(address, size); }
void drawing_sent(bool first) { video_sent(first); }
static atomic_bool looking;
void device_thread(void *(*run)(void *), void *argument); /* of devices.h, whose Event is not the one of libnx */
static void *look(void *nothing) {
    host_thread(700, "conferência"); /* as one of the program */
    video_look();
    return nothing;
}
void drawing_start(void) { if (!atomic_exchange(&looking, true)) device_thread(look, NULL); }
void drawing_stop(void) { if (atomic_exchange(&looking, false)) video_look_stop(); }
bool drawing_something(void) { return something; }
uint64_t drawing_frames(void) { return atomic_load(&frames); }
bool drawing_window(void *window) {
    for (int i = 0; pthread_mutex_trylock(&lock); ++i) { /* who has it may have stopped for ever */
        if (i == 300) return false;
        svcSleepThread(10000000);
    }
    const bool more = appletGetOperationMode() == AppletOperationMode_Console; /* the TV; the screen of the console has 1280x720 */
    video_window(window, more ? 1920 : 1280, more ? 1080 : 720);
    pthread_mutex_unlock(&lock);
    return true;
}
void drawing_report(void) {
    if (state != WORKS) return;
    static VideoStats before;
    VideoStats s;
    pthread_mutex_lock(&ended_lock);
    s = ended;
    pthread_mutex_unlock(&ended_lock);
#define SINCE(name) (unsigned long long)s.name, (unsigned long long)(s.name - before.name)
    printf("desenho: %llu pedidos (+%llu), %llu feitos (+%llu), %llu deixados (+%llu), %llu limpezas; %llu contas pedidas, %llu feitas (+%llu), %llu desenhos que as usam (+%llu), %llu regravadas; %llu com estêncil (+%llu); %llu quadros com imagem (+%llu), "
           "%llu sem (+%llu)\n", SINCE(draws), SINCE(drawn), SINCE(skipped), (unsigned long long)s.clears, (unsigned long long)s.dispatches, SINCE(computed), SINCE(fed), (unsigned long long)s.rewritten, SINCE(stencil), SINCE(presented),
           SINCE(missing));
    printf("desenho: %u shaders (%u compilados agora, %u com erro), %u superfícies, %u texturas (%u não lidas, %u trocadas, %u tiradas), %u entradas não lidas, %u recusas, "
           "%llu leituras do que é desenhado, %llu devoluções ao jogo, %llu recortes, %llu vezes sem espaço, %u superfícies que viraram outra coisa, %u paradas da placa; imagens: %llu MiB\n", s.shaders, s.compiled, s.bad_shaders, s.targets, s.textures,
           s.bad_textures, s.reloaded, s.evicted, s.bad_inputs, s.refused, (unsigned long long)s.feedback, (unsigned long long)s.returned, (unsigned long long)s.cuts, (unsigned long long)s.full_rings,
           s.replaced, s.faults, (unsigned long long)(s.image_bytes >> 20));
    static const char *const parts[VIDEO_PARTS] = {"fora daqui", "preparo", "shaders", "índices", "buffers", "texturas", "pontos", "contas", "envio", "espera pela tela", "espera pela placa"};
    static const char *const kinds[VIDEO_WORKS] = {"sombras", "cenário", "efeitos e interface", "efeitos menores", "contas", "cópias e tela", "quadros gerados"};
    if (s.shaders != before.shaders) {
        static const char *const makings[VIDEO_MAKINGS] = {"tradução", "cartão", "compilação"};
        printf("desenho: +%u shaders, %u com a tradução do cartão;", s.shaders - before.shaders, s.recalled - before.recalled);
        for (int i = 0; i < VIDEO_MAKINGS; ++i)
            printf(" %s %.0f ms (o mais demorado até agora: %.0f)%s", makings[i], (double)armTicksToNs(s.making[i] - before.making[i]) / 1e6, (double)armTicksToNs(s.slowest[i]) / 1e6, i < VIDEO_MAKINGS - 1 ? "," : ";");
        printf(" %u não voltaram iguais; no começo o cartão tinha %u traduções e %u módulos, %.1f MiB\n", s.unlike, s.known_translations, s.known_modules, (double)s.known_bytes / 1048576);
    }
    const uint64_t frames = s.presented - before.presented;
    if (frames) {
        printf("desenho: ms por quadro:");
        for (int i = 0; i < VIDEO_PARTS; ++i) printf("%s %s %.1f", i ? "," : "", parts[i], (double)armTicksToNs(s.time[i] - before.time[i]) / 1e6 / (double)frames);
        printf("; %.1f MiB copiados por quadro", (double)(s.copied - before.copied) / 1048576 / (double)frames);
        if (s.compared != before.compared) printf(", %.0f%% iguais aos do quadro anterior", 100 * (double)(s.repeated - before.repeated) / (double)(s.compared - before.compared));
        printf("; %.1f MiB por quadro das cópias que ficam na placa, que são %.1f MiB (%llu mudaram)", (double)(s.kept_used - before.kept_used) / 1048576 / (double)frames, (double)s.kept_bytes / 1048576, (unsigned long long)(s.kept_changed - before.kept_changed));
        printf("\ndesenho: por quadro: %.1f barreiras completas, %.1f parciais, %.1f trocas de superfície; em blocos:", (double)(s.full_barriers - before.full_barriers) / (double)frames,
               (double)(s.barriers - before.barriers) / (double)frames, (double)(s.binds - before.binds) / (double)frames);
        for (int i = 0; i <= VIDEO_SMALL; ++i) {
            static const int sides[VIDEO_WAYS] = VIDEO_SIDES;
            printf("%s %s ", i ? ";" : "", kinds[i]);
            if (s.tiled[i] < 0) printf("a escolher");
            else printf(s.tiled[i] ? "de %d" : "não", s.tiled[i]);
            for (int k = 0; k < VIDEO_WAYS; ++k) if (s.trial_frames[i][k]) printf(", %d: %.2f ms em %llu", sides[k], (double)s.trial_time[i][k] / 1e6 / (double)s.trial_frames[i][k], (unsigned long long)s.trial_frames[i][k]);
        }
        printf("; leitura das contas %s", s.nearer < 0 ? "a escolher" : s.nearer ? "pelo cache de perto" : "direta");
        for (int k = 0; k < 2; ++k) if (s.near_frames[k]) printf(", %s: %.2f ms em %llu", k ? "de perto" : "direta", (double)s.near_time[k] / 1e6 / (double)s.near_frames[k], (unsigned long long)s.near_frames[k]);
        printf("\n");
    }
    if (frames) printf("desenho: conferência do que mudou, por quadro: %.0f adiantadas pela outra thread, %.0f na hora; %llu quadros em que ela ainda não tinha acabado\n",
                       (double)(s.looked_ahead - before.looked_ahead) / (double)frames, (double)(s.looked_here - before.looked_here) / (double)frames, (unsigned long long)(s.looked_late - before.looked_late));
    if (s.between_copies != before.between_copies || s.between_made != before.between_made)
        printf("desenho: %llu quadros gerados (+%llu, para +%llu do jogo), %llu trocados por causa de um corte (+%llu); %llu cópias da cena antes da interface (+%llu)\n", SINCE(between_made), (unsigned long long)frames, SINCE(between_cuts), SINCE(between_copies));
    const uint64_t measured = s.card_frames - before.card_frames;
    if (measured) {
        double total = 0;
        printf("desenho: ms da placa por quadro:");
        for (int i = 0; i < VIDEO_WORKS; ++i) {
            const double ms = (double)(s.card[i] - before.card[i]) / 1e6 / (double)measured;
            total += ms;
            printf("%s %s %.1f", i ? "," : "", kinds[i], ms);
        }
        printf("; total %.1f; %.2f milhões de pixels e %.0f mil pontos calculados por quadro\n", total, (double)(s.fragments - before.fragments) / 1e6 / (double)measured,
               (double)(s.vertices - before.vertices) / 1e3 / (double)measured);
        printf("desenho: placa parada, ms por quadro: %.1f sem ter o que fazer, %.1f à espera da tela; %.1f pedaços por quadro mandados antes do fim\n", (double)(s.card[VIDEO_IDLE] - before.card[VIDEO_IDLE]) / 1e6 / (double)measured,
               (double)(s.card[VIDEO_SCREEN] - before.card[VIDEO_SCREEN]) / 1e6 / (double)measured, frames ? (double)(s.pieces - before.pieces) / (double)frames : 0);
        printf("desenho: milhões de pixels por quadro:");
        for (int i = 0; i <= VIDEO_SMALL; ++i) printf("%s %s %.2f", i ? "," : "", kinds[i], (double)(s.shaded[i] - before.shaded[i]) / 1e6 / (double)measured);
        printf("; %.1f desenhos por quadro sem o shader das cores, que ninguém gravava\n", frames ? (double)(s.unshaded - before.unshaded) / (double)frames : 0);
    }
    printf("desenho: %llu limpezas de profundidade por retângulo feitas de uma vez (+%llu), %.1f milhões de pontos (+%.1f); %llu desenhadas (+%llu): %llu pela forma, %llu pelos ajustes, %llu pelo estêncil, %llu pelo shader, %llu pela memória, %llu pelo lugar; %u desenhos com desvio de profundidade, que não é feito\n", SINCE(fills), (double)s.filled / 1e6,
           (double)(s.filled - before.filled) / 1e6, SINCE(slow_fills), (unsigned long long)s.fill_problems[VIDEO_FILL_SHAPE], (unsigned long long)s.fill_problems[VIDEO_FILL_STATE], (unsigned long long)s.fill_problems[VIDEO_FILL_STENCIL],
           (unsigned long long)s.fill_problems[VIDEO_FILL_SHADER], (unsigned long long)s.fill_problems[VIDEO_FILL_MEMORY], (unsigned long long)s.fill_problems[VIDEO_FILL_PLACE], s.moved);
    if (s.heavy_turn != before.heavy_turn)
        for (int i = 0; i < VIDEO_HEAVIEST && s.heaviest[i].ms >= .1f; ++i) {
            const VideoHeavy *const h = &s.heaviest[i];
            printf("pesado: %s, shader %016llx (%u bytes, %u texturas): %.2f ms, %.2f milhões de pixels, %.1f desenhos e %.0f mil pontos por quadro; profundidade %s", kinds[h->kind], (unsigned long long)h->shader, h->bytes, h->textures, (double)h->ms, (double)h->pixels,
                   (double)h->draws, (double)h->corners, h->compare > 7 ? "não" : "conta ");
            if (h->compare < 8) printf("%u", h->compare);
            printf("%s%s%s%s\n", h->how & VIDEO_WRITES_DEPTH ? ", grava" : "", h->how & VIDEO_MIXES ? ", mistura" : "", h->how & VIDEO_HOLES ? ", pode deixar pontos de fora" : "", h->how & VIDEO_NO_COLORS ? ", sem cores" : "");
        }
    before = s;
}
