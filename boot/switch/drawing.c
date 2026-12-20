/* SPDX-License-Identifier: GPL-2.0-or-later
 * Between the video card of the program (boot/gpu.c) and who draws (video/draw.cpp), which only takes one thread at a time.
 * It starts with the first draw, and the window comes when there is something to show (boot/switch/main.c). */
#include "../boot.h"
#include "../drawing.h"
#include "video.h"
#include "shaders.h"
#include <pthread.h>
#include <stdio.h>
#include <switch.h>
#include <sys/stat.h>

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static enum { NEVER, WORKS, FAILS } state;
static bool something;
static void say(const char *text) { printf("desenho: %s\n", text); }
static bool enter(void) { /* with the lock, if it is true */
    pthread_mutex_lock(&lock);
    if (state == NEVER) {
        mkdir("sdmc:/switch/victory-nx/shaders", 0777);
        state = video_start("sdmc:/switch/victory-nx/shaders", say) ? WORKS : FAILS;
        puts(state == WORKS ? "desenho: a placa de vídeo está pronta" : "desenho: a placa de vídeo não começou");
    }
    if (state == WORKS) return true;
    pthread_mutex_unlock(&lock);
    return false;
}

int shader_can_read(uint64_t address, uint64_t size) { return guest_memory_has((const void *)(uintptr_t)address, size); }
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
void drawing_present(const void *surface, uint32_t width, uint32_t height, bool bgra) {
    if (!enter()) return;
    if (video_present((uintptr_t)surface, width, height, bgra) && !something) {
        something = true;
        puts("desenho: primeiro quadro com imagem");
    }
    pthread_mutex_unlock(&lock);
}
bool drawing_something(void) { return something; }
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
    if (state != WORKS || pthread_mutex_trylock(&lock)) return;
    static VideoStats before;
    VideoStats s;
    video_stats(&s);
    pthread_mutex_unlock(&lock);
#define SINCE(name) (unsigned long long)s.name, (unsigned long long)(s.name - before.name)
    printf("desenho: %llu pedidos (+%llu), %llu feitos (+%llu), %llu deixados (+%llu), %llu limpezas, %llu contas não feitas; %llu quadros com imagem (+%llu), "
           "%llu sem (+%llu)\n", SINCE(draws), SINCE(drawn), SINCE(skipped), (unsigned long long)s.clears, (unsigned long long)s.dispatches, SINCE(presented),
           SINCE(missing));
    printf("desenho: %u shaders (%u compilados agora, %u com erro), %u superfícies, %u texturas (%u não lidas, %u trocadas, %u tiradas), %u entradas não lidas, %u recusas, "
           "%llu leituras do que é desenhado, %llu recortes, %llu vezes sem espaço, %u superfícies que viraram outra coisa; imagens: %llu MiB\n", s.shaders, s.compiled, s.bad_shaders, s.targets, s.textures,
           s.bad_textures, s.reloaded, s.evicted, s.bad_inputs, s.refused, (unsigned long long)s.feedback, (unsigned long long)s.cuts, (unsigned long long)s.full_rings,
           s.replaced, (unsigned long long)(s.image_bytes >> 20));
    before = s;
}
