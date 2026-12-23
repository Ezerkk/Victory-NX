/* SPDX-License-Identifier: GPL-2.0-or-later
 * Between the video card of the program (boot/gpu.c) and who draws (video/draw.cpp), which only takes one thread at a time.
 * It starts with the first draw, and the window comes when there is something to show (boot/switch/main.c). */
#include "../boot.h"
#include "../drawing.h"
#include "video.h"
#include "shaders.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <switch.h>
#include <sys/stat.h>

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static enum { NEVER, WORKS, FAILS } state;
static bool something;
static _Atomic uint64_t frames;
static void say(const char *text) { printf("desenho: %s\n", text); }
/* What who plays may choose. It stays in the card, where it can also be changed by hand. */
#define OPTIONS "sdmc:/switch/victory-nx/opcoes.txt"
static _Atomic unsigned shadows = 1; /* how many times smaller */
static void tell_options(void) { printf("opções: sombras com %s\n", atomic_load(&shadows) > 1 ? "metade da largura e da altura" : "o tamanho do jogo"); }
static void options_start(void) {
    FILE *file = fopen(OPTIONS, "r");
    char line[80];
    while (file && fgets(line, sizeof line, file)) if (!strncmp(line, "sombras=metade", 14)) atomic_store(&shadows, 2);
    if (file) fclose(file);
    tell_options();
}
void drawing_shadows(void) {
    const bool half = atomic_load(&shadows) == 1;
    atomic_store(&shadows, half ? 2 : 1);
    FILE *file = fopen(OPTIONS, "w");
    if (file) fprintf(file, "sombras=%s\n", half ? "metade" : "inteiras"), fclose(file);
    tell_options();
}
static bool enter(void) { /* with the lock, if it is true */
    pthread_mutex_lock(&lock);
    if (state == NEVER) {
        mkdir("sdmc:/switch/victory-nx/shaders", 0777);
        state = video_start("sdmc:/switch/victory-nx/shaders", say) ? WORKS : FAILS;
        puts(state == WORKS ? "desenho: a placa de vídeo está pronta" : "desenho: a placa de vídeo não começou");
        options_start();
        if (state == WORKS) video_shadows(atomic_load(&shadows));
    }
    if (state == WORKS) return true;
    pthread_mutex_unlock(&lock);
    return false;
}

int shader_can_read(uint64_t address, uint64_t size) { return guest_memory_has((const void *)(uintptr_t)address, size); }
int video_returns(uint64_t address) { return guest_memory_cached((const void *)(uintptr_t)address); }
void video_reads(uint64_t address, uint32_t size) { ahead_read(address, size); }
void drawing_draw(const uint32_t *registers, uint32_t count, uint32_t instances, uint32_t index_size, uint64_t indices) {
    if (!enter()) return;
    video_draw(registers, &(VideoDraw){count, instances, index_size, indices});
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
    photo_frame();
    const bool last = atomic_load(&photo_step) == 3;
    if (video_present((uintptr_t)surface, width, height, bgra) && !something) {
        something = true;
        puts("desenho: primeiro quadro com imagem");
    }
    video_shadows(atomic_load(&shadows));
    atomic_fetch_add(&frames, 1);
    pthread_mutex_lock(&ended_lock);
    video_stats(&ended);
    pthread_mutex_unlock(&ended_lock);
    if (last) atomic_store(&photo_step, 4);
    pthread_mutex_unlock(&lock);
}
void drawing_written(void) {
    if (state != WORKS) return;
    pthread_mutex_lock(&lock);
    video_written();
    pthread_mutex_unlock(&lock);
}
bool drawing_something(void) { return something; }
uint64_t drawing_frames(void) { return atomic_load(&frames); }
bool drawing_window(void *window) {
    for (int i = 0; pthread_mutex_trylock(&lock); ++i) { /* who has it may have stopped for ever */
        if (i == 300) return false;
        svcSleepThread(10000000);
    }
    video_window(window);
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
           "%llu leituras do que é desenhado, %llu devoluções ao jogo, %llu recortes, %llu vezes sem espaço, %u superfícies que viraram outra coisa; imagens: %llu MiB\n", s.shaders, s.compiled, s.bad_shaders, s.targets, s.textures,
           s.bad_textures, s.reloaded, s.evicted, s.bad_inputs, s.refused, (unsigned long long)s.feedback, (unsigned long long)s.returned, (unsigned long long)s.cuts, (unsigned long long)s.full_rings,
           s.replaced, (unsigned long long)(s.image_bytes >> 20));
    static const char *const parts[VIDEO_PARTS] = {"fora daqui", "preparo", "shaders", "índices", "buffers", "texturas", "pontos", "contas", "envio", "espera pela tela", "espera pela placa"};
    static const char *const kinds[VIDEO_KINDS] = {"sombras", "cenário", "efeitos e interface", "efeitos menores", "contas", "cópias e tela"};
    const uint64_t frames = s.presented - before.presented;
    if (frames) {
        printf("desenho: ms por quadro:");
        for (int i = 0; i < VIDEO_PARTS; ++i) printf("%s %s %.1f", i ? "," : "", parts[i], (double)armTicksToNs(s.time[i] - before.time[i]) / 1e6 / (double)frames);
        printf("; %.1f MiB copiados por quadro", (double)(s.copied - before.copied) / 1048576 / (double)frames);
        if (s.compared != before.compared) printf(", %.0f%% iguais aos do quadro anterior", 100 * (double)(s.repeated - before.repeated) / (double)(s.compared - before.compared));
        printf("\ndesenho: por quadro: %.1f barreiras completas, %.1f parciais, %.1f trocas de superfície; em blocos:", (double)(s.full_barriers - before.full_barriers) / (double)frames,
               (double)(s.barriers - before.barriers) / (double)frames, (double)(s.binds - before.binds) / (double)frames);
        for (int i = 0; i <= VIDEO_SMALL; ++i) {
            printf("%s %s %s", i ? ";" : "", kinds[i], s.tiled >> i & 1 ? "sim" : "não");
            for (int k = 0; k < 2; ++k) if (s.trial_frames[i][k]) printf(", %.2f ms %s em %llu", (double)s.trial_time[i][k] / 1e6 / (double)s.trial_frames[i][k], k ? "com" : "sem", (unsigned long long)s.trial_frames[i][k]);
        }
        printf("\n");
    }
    const uint64_t measured = s.card_frames - before.card_frames;
    if (measured) {
        double total = 0;
        printf("desenho: ms da placa por quadro:");
        for (int i = 0; i < VIDEO_KINDS; ++i) {
            const double ms = (double)(s.card[i] - before.card[i]) / 1e6 / (double)measured;
            total += ms;
            printf("%s %s %.1f", i ? "," : "", kinds[i], ms);
        }
        printf("; total %.1f; %.2f milhões de pixels e %.0f mil pontos calculados por quadro\n", total, (double)(s.fragments - before.fragments) / 1e6 / (double)measured,
               (double)(s.vertices - before.vertices) / 1e3 / (double)measured);
        printf("desenho: milhões de pixels por quadro:");
        for (int i = 0; i <= VIDEO_SMALL; ++i) printf("%s %s %.2f", i ? "," : "", kinds[i], (double)(s.shaded[i] - before.shaded[i]) / 1e6 / (double)measured);
        printf("; %.1f desenhos por quadro sem o shader das cores, que ninguém gravava; sombras com %s\n", frames ? (double)(s.unshaded - before.unshaded) / (double)frames : 0,
               atomic_load(&shadows) > 1 ? "metade do tamanho" : "o tamanho do jogo");
    }
    before = s;
}
