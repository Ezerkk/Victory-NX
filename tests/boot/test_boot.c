/* SPDX-License-Identifier: GPL-2.0-or-later
 * On the Switch, what run.py does on the PC: the program of game.c uses the system and says that all is as on the PS4.
 * Then it calls a function that does not exist, and it has to stop there with its name. */
#include "../../boot/boot.h"
#include "../check.h"
#include <pthread.h>
#include <switch.h>
#include <sys/stat.h>

#define FOLDER "sdmc:/switch/victory-nx/teste"
extern const X64Image game_image;
static const uint8_t image_bytes[] = {
#embed "boot/game/image.bin"
};
static const uint8_t film_bytes[] = {
#embed "film/filme.mp4"
};
void test_note(const char *format, ...) __attribute__((format(printf, 1, 2)));

static volatile bool stopped;
_Noreturn void boot_stopped(int status) { /* in a thread of the program: the test goes on in the first one */
    (void)status;
    stopped = true;
    if (!guest_context()) check_failed(__FILE__, __LINE__, "parou fora do programa", 1, 0);
    guest_thread_leave(0);
}

/* Threads that only count, all at the same time: they have to be in more than one core */
static volatile u32 cores_seen;
static void *busy(void *unused) {
    (void)unused;
    host_thread(700, "teste");
    for (const u64 end = armGetSystemTick() + armNsToTicks(200000000); armGetSystemTick() < end;)
        __atomic_fetch_or(&cores_seen, 1u << svcGetCurrentProcessorNumber(), __ATOMIC_RELAXED);
    return NULL;
}
static int test_cores(void) {
    pthread_t threads[8];
    for (int i = 0; i < 8; ++i) CHECK(!pthread_create(&threads[i], NULL, busy, NULL));
    for (int i = 0; i < 8; ++i) pthread_join(threads[i], NULL);
    u64 allowed = 0;
    svcGetInfo(&allowed, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0);
    CHECK(allowed == cores_seen);
    return 0;
}

static bool write_file(const char *path, size_t size, bool pattern) {
    FILE *file = fopen(path, "wb");
    if (!file) return false;
    setvbuf(file, NULL, _IOFBF, 1 << 16); /* in small pieces a slow card takes many seconds */
    for (uint32_t i = 0; i < size; ++i) fputc(pattern ? (uint8_t)(i * 7 + (i >> 8)) : 'a', file);
    return fclose(file) == 0;
}

int test_boot(void) {
    static const Boot boot = {&game_image, image_bytes, FOLDER "/jogo", FOLDER "/dados"};
    const char *const folders[] = {"sdmc:/switch/victory-nx", FOLDER, FOLDER "/jogo", FOLDER "/jogo/pasta"};
    for (int i = 0; i < 4; ++i) mkdir(folders[i], 0777);
    remove(FOLDER "/jogo/modo.txt");
    CHECK(write_file(FOLDER "/jogo/dados.bin", 3 << 20, true));
    FILE *film = fopen(FOLDER "/jogo/filme.mp4", "wb");
    CHECK(film && fwrite(film_bytes, 1, sizeof film_bytes, film) == sizeof film_bytes && !fclose(film));
    /* What the program prints says where it is, if it stops there */
    FILE *output = freopen(FOLDER "/saida.txt", "w", stdout);
    CHECK(output != NULL);
    setvbuf(stdout, NULL, _IOLBF, 1024);
    stopped = false;
    CHECK(boot_load(&boot));
    const int line = (int)boot_run();
    fflush(stdout);
    CHECK(!stopped);
    if (line) check_failed("game.c", line, "diferente do PS4", line, 0);

    CHECK(write_file(FOLDER "/jogo/modo.txt", 1, false));
    CHECK(boot_load(&boot));
    CHECK_EQ(boot_run(), 0);
    fflush(stdout);
    CHECK(stopped);
    remove(FOLDER "/jogo/modo.txt");
    remove(FOLDER "/jogo/dados.bin");
    remove(FOLDER "/jogo/filme.mp4");
    if (test_cores()) return 1;
    test_note("threads, memória, arquivos e relógios como no PS4; %d núcleos usados", __builtin_popcount(cores_seen));
    return 0;
}
