/* SPDX-License-Identifier: GPL-2.0-or-later
 * First program for the console: measures the memory, runs the tests of src/ on the real hardware and
 * shows the result with deko3d. The same text goes to sdmc:/switch/victory-nx/resultado.txt.
 * Nothing here uses or needs the game. */
#include "exception.h"
#include "graphics.h"
#include "memory.h"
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
enum { TEST_SECONDS = 45 }; /* without an answer, it seems to be stuck; if it comes later, it counts. A slow card takes a while */
static const uint32_t WHITE = RGB(235, 235, 245), GRAY = RGB(150, 155, 175), GREEN = RGB(110, 230, 130),
                      RED = RGB(255, 100, 100), YELLOW = RGB(255, 210, 90), ORANGE = RGB(255, 150, 60);

/* The lines of the screen, kept to be written to the file too */
enum { LINES = 64 }; /* the page has less, so what a good test says is only in the file */
static struct { char text[1400]; uint32_t color; bool only_file; } lines[LINES];
static int line_count;
static void __attribute__((format(printf, 2, 3))) add(uint32_t color, const char *format, ...) {
    if (line_count == LINES) return;
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(lines[line_count].text, sizeof lines[0].text, format, arguments);
    va_end(arguments);
    lines[line_count].only_file = false;
    lines[line_count++].color = color;
}

/* Tests: each tests/test_*.c is built with its main() renamed */
int test_event_flag(void);
int test_sync(void);
int test_offline(void);
int test_imports(void);
int test_demand(void); /* test_demand.c, here */
int test_recomp(void); /* tests/recomp */
int test_order(void); /* tests/recomp */
int test_ps4(void); /* tests/recomp */
int test_boot(void); /* tests/boot */
int test_film(void); /* tests/test_film.c */
int test_gpu(void); /* test_gpu.c, here */
int test_draw(void); /* test_draw.c, here */
int test_compiler(void); /* test_compiler.c, here */
int test_frames(void); /* test_frames.c, here */
int test_crash(void); /* test_crash.c, here */
int test_break(void); /* test_draw.c, here */
static int test_waits(void) { return test_event_flag() || test_sync(); }
enum { WAITING, RUNNING, PASSED, FAILED };
static struct { const char *name; int (*run)(void); atomic_int state; char message[1400]; } tests[] = {
    {"Sincronização (event flags e mutexes)", test_waits, WAITING, ""},
    {"Diálogos e serviços sem internet", test_offline, WAITING, ""},
    {"As 47 funções têm resposta", test_imports, WAITING, ""},
    {"Memória sob demanda", test_demand, WAITING, ""},
    {"Tradutor de x86-64", test_recomp, WAITING, ""},
    {"Ordem da memória entre núcleos", test_order, WAITING, ""},
    {"Executável no formato do PS4", test_ps4, WAITING, ""},
    {"Programa que usa o sistema como um jogo", test_boot, WAITING, ""},
    {"Filmes", test_film, WAITING, ""},
    {"Shaders do PS4 na placa de vídeo do Switch", test_gpu, WAITING, ""},
    {"Desenhos pedidos como no PS4", test_draw, WAITING, ""},
    {"Compilador de shaders, antigo e novo", test_compiler, WAITING, ""},
    {"Gerador de quadros", test_frames, WAITING, ""},
    {"Quebra de propósito não fecha o programa", test_crash, WAITING, ""},
    {"Placa de vídeo que para, e volta", test_break, WAITING, ""}, /* the last one: if it does not come back, the others are done */
};
enum { TESTS = sizeof tests / sizeof *tests };
static double seconds[TESTS]; /* that each one took */
static int current;         /* only the test thread uses these two */
static jmp_buf test_failed;

_Noreturn void check_failed(const char *file, int line, const char *what, long long got, long long want) {
    const char *name = strrchr(file, '/');
    snprintf(tests[current].message, sizeof tests[current].message, "%s:%d %s = %#llx, esperado %#llx",
             name ? name + 1 : file, line, what, (unsigned long long)got, (unsigned long long)want);
    longjmp(test_failed, 1);
}

/* Something worth seeing from a test that passed */
void __attribute__((format(printf, 1, 2))) test_note(const char *format, ...) {
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(tests[current].message, sizeof tests[current].message, format, arguments);
    va_end(arguments);
}

/* A fault in the test thread: it goes on in crashed(), which ends the test, or tells the test if it asked to know */
void (*volatile test_on_crash)(const char *what);
static void *test_thread;
static ExceptionInfo crash;
extern char _start[]; /* of the program: addr2line understands what is after it */

static _Noreturn void crashed(void) {
    static char what[128];
    const u32 class = crash.esr >> 26, status = crash.esr & 0x3f;
    const bool data = class == 0x24 || class == 0x25;
    snprintf(what, sizeof what, "quebrou em %#llx: %s %#llx (esr %#x)", (unsigned long long)(crash.pc - (u64)_start),
             data && status == 0x21 ? "endereço desalinhado" : data ? "memória proibida" : "exceção", (unsigned long long)crash.far, crash.esr);
    void (*tell)(const char *) = test_on_crash;
    test_on_crash = NULL;
    if (tell) tell(what);
    test_note("%s", what);
    longjmp(test_failed, 1);
}

static bool catch_crash(ExceptionInfo *info) {
    if (armGetTls() != test_thread) return false;
    crash = *info;
    info->sp &= ~15ull;
    info->pc = (u64)crashed;
    return true;
}

static void *run_tests(void *unused) {
    (void)unused;
    test_thread = armGetTls();
    exception_handler = catch_crash;
    for (current = 0; current < TESTS; ++current) {
        atomic_store(&tests[current].state, RUNNING);
        const u64 start = armGetSystemTick();
        int bad = setjmp(test_failed) ? 1 : tests[current].run();
        seconds[current] = (double)armTicksToNs(armGetSystemTick() - start) / 1e9;
        atomic_store(&tests[current].state, bad ? FAILED : PASSED);
    }
    exception_handler = NULL;
    return NULL;
}

/* Memory */
static u64 info(u32 type) {
    u64 value = 0;
    return R_SUCCEEDED(svcGetInfo(&value, type, CUR_PROCESS_HANDLE, 0)) ? value : 0;
}

static void measure_memory(void) {
    bool full = appletGetAppletType() == AppletType_Application;
    u32 version = hosversionGet();
    u64 addresses = info(InfoType_AslrRegionSize);
    bool wide = addresses > 1ull << 36, good;
    size_t available = memory_free(&good);
    add(WHITE, "Memória");
    add(full ? GREEN : YELLOW, "  Modo: %s", full ? "aplicativo (memória completa)" : "applet (memória reduzida)");
    add(GRAY, "  Total do programa: %llu MiB, em uso: %llu MiB", MIB(info(InfoType_TotalMemorySize)), MIB(info(InfoType_UsedMemorySize)));
    add(good ? GREEN : RED, "  Livre para o jogo: %llu MiB, %s", MIB(available), good ? "escrito e lido" : "FALHOU ao usar");
    add(wide ? GREEN : YELLOW, "  Endereços: %d bits (%llu MiB, alias %llu, heap %llu)", wide ? 39 : 36, MIB(addresses),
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
    add(WHITE, "Testes no console (versão %s)", VERSION);
    for (int i = 0; i < TESTS; ++i) {
        int state = atomic_load(&tests[i].state);
        bool frozen = stuck && state == RUNNING;
        char time[24] = "";
        if (state >= PASSED) snprintf(time, sizeof time, " (%.1f s)", seconds[i]);
        add(frozen ? RED : colors[state], "  %-8s %s%s", frozen ? "TRAVOU" : words[state], tests[i].name, time);
        if (state >= PASSED && tests[i].message[0]) {
            add(state == FAILED ? RED : GRAY, "    %s", tests[i].message);
            lines[line_count - 1].only_file = state == PASSED;
        }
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
    for (int i = 0, row = 1; i < line_count; ++i) if (!lines[i].only_file) page_text(&page, 2, row++, lines[i].color, lines[i].text);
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

/* As an application, ask the system to close it instead of going back to the loader: the one in Sphaira's
 * forwarders aborts when its own way of closing fails. From the album, going back leads to hbmenu. */
extern u32 __nx_applet_exit_mode;
static bool close_application(void) {
    bool application = appletGetAppletType() == AppletType_Application;
    if (application) __nx_applet_exit_mode = 1;
    return application;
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
    const bool application = close_application();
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
    bool started = pthread_create(&thread, NULL, run_tests, NULL) == 0, ended = false, stuck = false; /* ended: all the tests */
    const u64 start = armGetSystemTick();
    u64 progress = start;
    int previous = -1;

    while (appletMainLoop()) {
        padUpdate(&pad);
        if (padGetButtonsDown(&pad) & HidNpadButton_Plus) break;
        u64 now = armGetSystemTick();
        if (!ended) {
            int state = 0;
            for (int i = 0; i < TESTS; ++i) state = state * 4 + atomic_load(&tests[i].state);
            const bool changed = state != previous, was_stuck = stuck;
            if (changed) progress = now;
            previous = state;
            stuck = !started || armTicksToNs(now - progress) > TEST_SECONDS * 1000000000ull;
            if (changed || stuck != was_stuck) {
                line_count = fixed;
                const bool finished = add_tests(stuck);
                ended = finished && !stuck;
                const bool saved = save(); /* at each step: if a test closes the program, the file says which */
                if (finished) {
                    add(GRAY, "%s", saved ? "Salvo em " FOLDER "/resultado.txt" : "Não consegui salvar o resultado no cartão SD.");
                    add(GRAY, "Aperte + para sair.");
                }
                show(font);
            }
        }
        graphics_frame((float)armTicksToNs(now - start) / 1e9f);
    }
    graphics_stop();
    romfsExit();
    if (ended) pthread_join(thread, NULL);
    else if (!application) svcExitProcess(); /* the loader cannot unload it while a test thread still runs */
    return 0;
}
