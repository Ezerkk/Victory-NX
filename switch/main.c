/* SPDX-License-Identifier: GPL-2.0-or-later
 * First program for the console: measures the memory, runs the tests of src/ on the real hardware and
 * shows the result with deko3d. The same text goes to sdmc:/switch/victory-nx/resultado.txt.
 * Nothing here uses or needs the game. */
#include "graphics.h"
#include "page.h"
#include <pthread.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>
#include <sys/stat.h>

#define FOLDER "sdmc:/switch/victory-nx"
#define MIB(bytes) ((unsigned long long)(bytes) >> 20)
enum { TEST_SECONDS = 20 };
static const uint32_t WHITE = RGB(235, 235, 245), GRAY = RGB(150, 155, 175), GREEN = RGB(110, 230, 130),
                      RED = RGB(255, 100, 100), YELLOW = RGB(255, 210, 90), ORANGE = RGB(255, 150, 60);

/* The lines of the screen, kept to be written to the file too */
static struct { char text[160]; uint32_t color; } lines[PAGE_ROWS];
static int line_count;
static void __attribute__((format(printf, 2, 3))) add(uint32_t color, const char *format, ...) {
    if (line_count == PAGE_ROWS) return;
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(lines[line_count].text, sizeof lines[0].text, format, arguments);
    va_end(arguments);
    lines[line_count++].color = color;
}

/* Tests: each tests/test_*.c is built with its main() renamed */
int test_event_flag(void);
int test_offline(void);
int test_imports(void);
enum { WAITING, RUNNING, PASSED, FAILED };
static struct { const char *name; int (*run)(void); atomic_int state; char message[128]; } tests[] = {
    {"Sincronização (event flags)", test_event_flag, WAITING, ""},
    {"Diálogos e serviços sem internet", test_offline, WAITING, ""},
    {"As 47 funções têm resposta", test_imports, WAITING, ""},
};
enum { TESTS = sizeof tests / sizeof *tests };
static int current;         /* only the test thread uses these two */
static jmp_buf test_failed;

_Noreturn void check_failed(const char *file, int line, const char *what, long long got, long long want) {
    const char *name = strrchr(file, '/');
    snprintf(tests[current].message, sizeof tests[current].message, "%s:%d %s = %#llx, esperado %#llx",
             name ? name + 1 : file, line, what, (unsigned long long)got, (unsigned long long)want);
    longjmp(test_failed, 1);
}

static void *run_tests(void *unused) {
    (void)unused;
    for (current = 0; current < TESTS; ++current) {
        atomic_store(&tests[current].state, RUNNING);
        int bad = setjmp(test_failed) ? 1 : tests[current].run();
        atomic_store(&tests[current].state, bad ? FAILED : PASSED);
    }
    return NULL;
}

/* Memory */
static u64 info(u32 type) {
    u64 value = 0;
    return R_SUCCEEDED(svcGetInfo(&value, type, CUR_PROCESS_HANDLE, 0)) ? value : 0;
}

/* The largest single allocation, in steps of 1 MiB */
static size_t largest_block(void) {
    size_t low = 0, high = (size_t)8 << 30;
    while (high - low > 1 << 20) {
        size_t middle = low + (high - low) / 2;
        void *volatile block = malloc(middle); /* volatile: the compiler may drop an unused malloc */
        if (block) { low = middle; free(block); } else high = middle;
    }
    return low;
}

/* Writes to every page of it and reads back: memory that is there, not only promised */
static bool memory_works(size_t size) {
    volatile u64 *block = malloc(size);
    if (!block) return false;
    const size_t step = 4096 / sizeof(u64), count = size / sizeof(u64);
    bool good = true;
    for (size_t i = 0; i < count; i += step) block[i] = i ^ 0x5aa5;
    for (size_t i = 0; i < count && good; i += step) good = block[i] == (i ^ 0x5aa5);
    free((void *)block);
    return good;
}

static void measure_memory(void) {
    bool full = appletGetAppletType() == AppletType_Application;
    u32 version = hosversionGet();
    size_t block = largest_block();
    bool good = memory_works(block);
    add(WHITE, "Memória");
    add(full ? GREEN : YELLOW, "  Modo: %s", full ? "aplicativo (memória completa)" : "applet (memória reduzida)");
    add(GRAY, "  Total do programa: %llu MiB, em uso: %llu MiB", MIB(info(InfoType_TotalMemorySize)), MIB(info(InfoType_UsedMemorySize)));
    add(good ? GREEN : RED, "  Maior bloco livre: %llu MiB, %s", MIB(block), good ? "escrito e lido" : "FALHOU ao usar");
    add(GRAY, "  Reserva do sistema para mapear memória: %llu MiB", MIB(info(InfoType_SystemResourceSizeTotal)));
    add(GRAY, "  Endereços: total %llu MiB, alias %llu MiB, heap %llu MiB", MIB(info(InfoType_AslrRegionSize)),
        MIB(info(InfoType_AliasRegionSize)), MIB(info(InfoType_HeapRegionSize)));
    add(GRAY, "  Núcleos permitidos: %d, sistema %u.%u.%u", __builtin_popcountll(info(InfoType_CoreMask)),
        HOSVER_MAJOR(version), HOSVER_MINOR(version), HOSVER_MICRO(version));
    if (!full) add(YELLOW, "  Para a medida certa, abra o menu segurando R ao iniciar um jogo.");
}

/* Adds the tests to the lines; true when no test is left to wait for */
static bool add_tests(bool stuck) {
    static const char *const words[] = {"espera", "rodando", "passou", "FALHOU"};
    const uint32_t colors[] = {GRAY, YELLOW, GREEN, RED};
    int passed = 0, done = 0;
    add(WHITE, "Testes no console");
    for (int i = 0; i < TESTS; ++i) {
        int state = atomic_load(&tests[i].state);
        bool frozen = stuck && state == RUNNING;
        add(frozen ? RED : colors[state], "  %-8s %s", frozen ? "TRAVOU" : words[state], tests[i].name);
        if (state == FAILED) add(RED, "    %s", tests[i].message);
        passed += state == PASSED;
        done += state >= PASSED;
    }
    add(WHITE, " ");
    if (stuck || done == TESTS) add(passed == TESTS ? GREEN : RED, "Resultado: %d de %d testes passaram", passed, TESTS);
    else add(YELLOW, "Testando...");
    return stuck || done == TESTS;
}

static void show(const uint16_t *font) {
    Page page = {graphics_page(), font};
    page_clear(&page);
    for (int i = 0; i < line_count; ++i) page_text(&page, 2, i + 1, lines[i].color, lines[i].text);
    graphics_update_page();
}

static bool save(void) {
    mkdir("sdmc:/switch", 0777);
    mkdir(FOLDER, 0777);
    FILE *file = fopen(FOLDER "/resultado.txt", "w");
    if (!file) return false;
    for (int i = 0; i < line_count; ++i) fprintf(file, "%s\n", lines[i].text);
    return fclose(file) == 0;
}

/* Without graphics the only way to say something is the text console */
static int fail(const char *why) {
    consoleInit(NULL);
    printf("Victory-Nx: %s\nAperte + para sair.\n", why);
    PadState pad;
    padInitializeDefault(&pad);
    while (appletMainLoop()) {
        padUpdate(&pad);
        if (padGetButtonsDown(&pad) & HidNpadButton_Plus) break;
        consoleUpdate(NULL);
    }
    consoleExit(NULL);
    return 1;
}

int main(void) {
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    add(ORANGE, "Victory-Nx - base para o Switch");
    add(GRAY, "Este programa não contém nem usa arquivos do jogo.");
    add(WHITE, " ");
    measure_memory(); /* before deko3d takes its share */
    add(WHITE, " ");
    const int fixed = line_count;

    if (R_FAILED(romfsInit())) return fail("romfs nao abriu");
    if (!graphics_start()) return fail("shaders nao carregaram");
    const uint16_t *font = consoleGetDefault()->font.gfx;
    PadState pad;
    padInitializeDefault(&pad);
    pthread_t thread;
    bool started = pthread_create(&thread, NULL, run_tests, NULL) == 0, finished = false, stuck = false;
    const u64 start = armGetSystemTick();
    u64 progress = start;
    int previous = -1;

    while (appletMainLoop()) {
        padUpdate(&pad);
        if (padGetButtonsDown(&pad) & HidNpadButton_Plus) break;
        u64 now = armGetSystemTick();
        if (!finished) {
            int state = 0;
            for (int i = 0; i < TESTS; ++i) state = state * 4 + atomic_load(&tests[i].state);
            stuck = !started || armTicksToNs(now - progress) > TEST_SECONDS * 1000000000ull;
            if (state != previous || stuck) {
                previous = state;
                progress = now;
                line_count = fixed;
                finished = add_tests(stuck);
                if (finished) {
                    add(GRAY, "%s", save() ? "Salvo em " FOLDER "/resultado.txt" : "Não consegui salvar o resultado no cartão SD.");
                    add(GRAY, "Aperte + para sair.");
                }
                show(font);
            }
        }
        graphics_frame((float)armTicksToNs(now - start) / 1e9f);
    }
    graphics_stop();
    romfsExit();
    if (stuck || !finished) svcExitProcess(); /* a test thread is still running inside this program */
    pthread_join(thread, NULL);
    return 0;
}
