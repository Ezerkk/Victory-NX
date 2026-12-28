/* SPDX-License-Identifier: GPL-2.0-or-later
 * Runs a translated program on the console and shows what it and the system say, until it stops. The same text goes to
 * sdmc:/switch/victory-nx/jogo.txt. The program's files are in sdmc:/switch/victory-nx/jogo, and what it writes goes to
 * sdmc:/switch/victory-nx/dados. With OPENING, the text is only on the screen if it stops or if it is asked for: before the first
 * image there is a drawing (opening.h). */
#include "../boot.h"
#include "../drawing.h"
#include "../menu.h"
#include "../opening.h"
#include "../../switch/demand.h"
#include "../../switch/exception.h"
#include "../../switch/page.h"
#include "profile.h"
#include "fps_shared.h"
#include "speed.h"
#include <malloc.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <switch.h>
#include <sys/iosupport.h>
#include <sys/stat.h>

#define FOLDER "sdmc:/switch/victory-nx"
extern const X64Image GAME_IMAGE;

/* ---- What is printed, by any thread. Only the main one writes it, so that the program does not wait for the card. */
enum { PENDING = 256 << 10, SHOWN = PAGE_ROWS - 3, LINE_SIZE = 200 };
static Mutex pending_lock;
static char pending[PENDING], taken[PENDING];
static size_t pending_size, pending_lost;
static ssize_t keep(struct _reent *r, void *file, const char *text, size_t size) {
    (void)r; (void)file;
    mutexLock(&pending_lock);
    const size_t fits = size < PENDING - pending_size ? size : PENDING - pending_size;
    memcpy(pending + pending_size, text, fits);
    pending_size += fits;
    pending_lost += size - fits;
    mutexUnlock(&pending_lock);
    return (ssize_t)size;
}
static const devoptab_t output = {.name = "saida", .write_r = keep};

static char lines[SHOWN][LINE_SIZE];
static int line_count;
static size_t line_size;
static void show_text(const char *text, size_t size) { /* the last lines stay on the screen */
    for (size_t i = 0; i < size; ++i) {
        char *line = lines[line_count % SHOWN];
        if (text[i] != '\n') {
            if (line_size < LINE_SIZE - 1) line[line_size++] = text[i];
            line[line_size] = 0;
            continue;
        }
        lines[++line_count % SHOWN][0] = 0;
        line_size = 0;
    }
}
static bool save_output(void) { /* true: there was something */
    mutexLock(&pending_lock);
    const size_t size = pending_size, lost = pending_lost;
    memcpy(taken, pending, size);
    pending_size = pending_lost = 0;
    mutexUnlock(&pending_lock);
    if (!size) return false;
    show_text(taken, size);
    static bool started;
    if (!started) { /* opening it again by accident does not erase what the last time has to say */
        remove(FOLDER "/jogo-anterior.txt");
        rename(FOLDER "/jogo.txt", FOLDER "/jogo-anterior.txt");
    }
    FILE *file = fopen(FOLDER "/jogo.txt", started ? "a" : "w"); /* closed each time: the card has it even if all stops */
    started = true;
    if (!file) return true;
    fwrite(taken, 1, size, file);
    if (lost) fprintf(file, "\n(faltam %zu bytes)\n", lost);
    fclose(file);
    return true;
}

/* ---- The end ---- */
static atomic_bool stopped;
static _Noreturn void wait_for_ever(void) { for (;;) svcSleepThread(1000000000); }
_Noreturn void boot_stopped(int status) {
    (void)status;
    fflush(stdout);
    atomic_store(&stopped, true);
    wait_for_ever();
}

static ExceptionInfo crash;
static atomic_bool crashing;
extern char _start[];
static _Noreturn void crashed(void) {
    static char what[160];
    const u32 class = crash.esr >> 26, status = crash.esr & 0x3f;
    const bool data = class == 0x24 || class == 0x25;
    const DemandStats memory = demand_stats();
    snprintf(what, sizeof what, "quebrou: %s %#llx (código em %#llx, de %#llx, esr %#x; memória %zu MiB, %llu pedidos)",
             !data ? "exceção" : status == 0x21 ? "endereço desalinhado" : crash.esr & 0x40 ? "ao escrever em" : "ao ler",
             (unsigned long long)crash.far, (unsigned long long)(crash.pc - (u64)_start), (unsigned long long)(crash.lr - (u64)_start),
             crash.esr, memory.committed >> 20, (unsigned long long)memory.faults);
    boot_crash(what);
}
static bool catch_crash(ExceptionInfo *info) {
    const bool first = !atomic_exchange(&crashing, true);
    if (first) crash = *info;
    info->sp &= ~15ull;
    info->pc = first ? (u64)crashed : (u64)wait_for_ever; /* the others would only hide the first one */
    return true;
}

static void *play(void *unused) {
    (void)unused;
    FILE *file = fopen("romfs:/image.bin", "rb");
    void *bytes = malloc(GAME_IMAGE.size);
    if (!file || !bytes || fread(bytes, 1, GAME_IMAGE.size, file) != GAME_IMAGE.size) boot_stop("não consegui ler o programa");
    fclose(file);
    if (!boot_load(&(Boot){&GAME_IMAGE, bytes, FOLDER "/jogo", FOLDER "/dados"}))
        boot_stop("sem memória: abra como aplicativo, não pelo álbum");
    free(bytes);
    const u64 result = boot_run();
    printf("o programa terminou: %llu\n", (unsigned long long)result);
    boot_stopped(0);
}

/* ---- Photos of what the program draws, for who cannot see the screen. They are only for the owner of the program. */
enum { WIDE = 1280, HIGH = 720, HEADER = 54 };
static bool save_photo(const char *name, const uint32_t *pixels) {
    static uint8_t file_bytes[HEADER + WIDE * HIGH * 3]; /* a BMP: 24 bits, the last row first */
    const uint32_t numbers[] = {sizeof file_bytes, 0, HEADER, 40, WIDE, HIGH, 1 | 24 << 16, 0, WIDE * HIGH * 3};
    memcpy(file_bytes, "BM", 2);
    memcpy(file_bytes + 2, numbers, sizeof numbers);
    for (int y = 0; y < HIGH; ++y)
        for (int x = 0; x < WIDE; ++x) {
            const uint32_t c = pixels[(HIGH - 1 - y) * WIDE + x];
            uint8_t *to = file_bytes + HEADER + (y * WIDE + x) * 3;
            to[0] = (uint8_t)(c >> 16), to[1] = (uint8_t)(c >> 8), to[2] = (uint8_t)c;
        }
    FILE *file = fopen(name, "wb");
    const bool good = file && fwrite(file_bytes, 1, sizeof file_bytes, file) == sizeof file_bytes;
    if (file) fclose(file);
    return good;
}
static const unsigned photo_times[] = {3, 10, 20, 40, 60, 90, 120, 150, 200, 250, 300, 360, 420}; /* seconds after the first image */
static void photos(u64 now, bool pressed) { /* at those times, and when who plays asks */
    static uint32_t *pixels;
    static u64 first;
    static unsigned taken_count, time_count;
    static bool asked, wanted;
    enum { TIMES = sizeof photo_times / sizeof *photo_times, MOST = 60 };
    wanted |= pressed;
    if (!drawing_something() || taken_count == MOST) return;
    if (!first) first = now;
    if (!pixels && !(pixels = malloc(3 * WIDE * HIGH * 4))) return;
    if (!asked) {
        static bool kept;
        if (!kept) { /* the ones of the last time stay in another folder, as its log does */
            kept = true;
            fsdevDeleteDirectoryRecursively(FOLDER "/fotos-anteriores");
            rename(FOLDER "/fotos", FOLDER "/fotos-anteriores");
        }
        const bool due = time_count < TIMES && now - first >= photo_times[time_count] * 1000000000ull;
        if (!due && !wanted) return;
        time_count += due;
        wanted = false;
        char all[80]; /* the ones asked by hand also say every draw */
        snprintf(all, sizeof all, FOLDER "/fotos/foto%u.txt", taken_count + 1);
        mkdir(FOLDER "/fotos", 0777);
        drawing_photo(pixels, due ? NULL : all);
        asked = true;
        return;
    }
    if (!drawing_photo_done()) return;
    asked = false;
    char name[80];
    mkdir(FOLDER "/fotos", 0777);
    snprintf(name, sizeof name, FOLDER "/fotos/foto%u.bmp", ++taken_count);
    const bool good = save_photo(name, pixels);
    if (pixels[WIDE * HIGH]) { /* made between this one and the one before: it is opaque */
        char between[80];
        snprintf(between, sizeof between, FOLDER "/fotos/foto%u-gerado.bmp", taken_count);
        save_photo(between, pixels + WIDE * HIGH);
        snprintf(between, sizeof between, FOLDER "/fotos/foto%u-anterior.bmp", taken_count);
        save_photo(between, pixels + 2 * WIDE * HIGH);
    }
    printf("foto %u, aos %u s da primeira imagem: %s\n", taken_count, (unsigned)((now - first) / 1000000000), good ? name : "não consegui salvar");
}

static void open_screen(Framebuffer *screen) { /* for the text and the opening */
    framebufferCreate(screen, nwindowGetDefault(), PAGE_WIDTH, PAGE_HEIGHT, PIXEL_FORMAT_RGBA_8888, 2);
    framebufferMakeLinear(screen);
}

static void show_page(Framebuffer *screen, const uint16_t *font, bool ended) {
    u32 stride;
    Page page = {(uint32_t *)framebufferBegin(screen, &stride), font};
    page_clear(&page);
    page_text(&page, 1, 0, RGB(255, 150, 60), ended ? "Victory-Nx: parou. Aperte + para sair; o texto está em " FOLDER "/jogo.txt"
                                                    : "Victory-Nx: rodando. + e -: sair. Os dois analógicos: imagem. - e analógico direito: menu");
    for (int i = 0; i < SHOWN; ++i) {
        const char *line = lines[(line_count + 1 + i) % SHOWN];
        page_text(&page, 1, i + 2, !strncmp(line, "PAROU", 5) ? RGB(255, 100, 100) : RGB(235, 235, 245), line);
    }
    framebufferEnd(screen);
}
/* It stays on the screen: it is drawn again only when it changes, not to take time from who loads the program */
enum { NOTHING, OPENED, SLOW, SLOW_AFTER = 30 /* seconds */ };
static int show_opening(Framebuffer *screen, const uint16_t *font, int drawn, u64 since) {
    const int now = since > SLOW_AFTER * 1000000000ull ? SLOW : OPENED;
    if (now == drawn) {
        svcSleepThread(16000000);
        return drawn;
    }
    u32 stride;
    Page page = {(uint32_t *)framebufferBegin(screen, &stride), font};
    opening_draw(&page, "Victory-Nx " NUMBER, now == SLOW);
    framebufferEnd(screen);
    return now;
}

/* ---- The menu over the image (menu.h), and what is chosen in it ---- */
#define OPTIONS_FILE FOLDER "/opcoes.txt"
static Options options;
static Menu menu;
static bool docked;
static void use_options(void) {
    const int lines = docked ? options.docked : options.handheld;
    printf("opções: agora %d linhas (%s), anisotrópico %d, filtro %d, quadros gerados %d\n", lines, docked ? "na TV" : "no portátil", options.anisotropy, options.filter, options.between);
    drawing_options(lines, options.anisotropy, options.filter, options.between);
}
/* The program asks the PS4 for its language as it starts (runtime_services.c of PS4 Core), so this comes before it */
static void use_language(void) {
    int language = options.language;
    if (language == LANGUAGE_CONSOLE) {
        u64 code = 0;
        SetLanguage here = SetLanguage_ENUS;
        Result result = setInitialize();
        if (R_SUCCEEDED(result)) {
            result = setGetSystemLanguage(&code);
            if (R_SUCCEEDED(result)) result = setMakeLanguage(code, &here);
            setExit();
        }
        if (R_FAILED(result)) printf("idioma: não consegui ler o do console (%#x)\n", result);
        language = options_language(R_SUCCEEDED(result) ? (int)here : -1);
    }
    char number[12];
    snprintf(number, sizeof number, "%d", language);
    setenv("TLG_LANGUAGE", number, 1);
    printf("idioma: o jogo recebe o %d do PS4\n", language);
}
static void show_menu(const uint16_t *font) {
    static uint32_t *pixels;
    if (!pixels && !(pixels = malloc(sizeof(uint32_t) * PAGE_WIDTH * PAGE_HEIGHT))) return;
    Page page = {pixels, font};
    menu_draw(&menu, &options, docked, &page);
    drawing_menu(pixels, MENU_WIDTH, MENU_HEIGHT, PAGE_WIDTH);
}
static void close_menu(void) {
    menu.open = false;
    drawing_menu(NULL, 0, 0, 0);
    host_pad_hold(false);
    options_save(&options, OPTIONS_FILE);
}
static void use_menu(u64 down, u64 held, bool image, const uint16_t *font) {
    const bool asked = down && held & HidNpadButton_Minus && held & HidNpadButton_StickR && !(held & (HidNpadButton_StickL | HidNpadButton_Plus));
    if (!menu.open) {
        if (!asked || !image) return;
        menu.open = true;
        menu.no_pack = access(FOLDER "/limitlessnx-network.pack", R_OK);
        host_pad_hold(true);
        show_menu(font);
        return;
    }
    static const struct { u64 button; unsigned what; } keys[] = {
        {HidNpadButton_AnyUp, MENU_UP}, {HidNpadButton_AnyDown, MENU_DOWN}, {HidNpadButton_AnyLeft, MENU_LEFT}, {HidNpadButton_AnyRight, MENU_RIGHT}, {HidNpadButton_B, MENU_CLOSE}};
    unsigned pressed = 0;
    for (size_t i = 0; i < sizeof keys / sizeof *keys; ++i) if (down & keys[i].button) pressed |= keys[i].what;
    if (asked || !image) pressed = MENU_CLOSE;
    if (!pressed) return;
    if (menu_press(&menu, &options, pressed)) use_options();
    if (menu.open) show_menu(font);
    else close_menu();
}

/* As in switch/main.c: an application asks the system to close it, instead of going back to the loader */
extern u32 __nx_applet_exit_mode;

int main(void) {
    const bool application = appletGetAppletType() == AppletType_Application;
    if (application) __nx_applet_exit_mode = 1;
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeDefault(&pad);
    mkdir("sdmc:/switch", 0777);
    mkdir(FOLDER, 0777);
    devoptab_list[STD_OUT] = devoptab_list[STD_ERR] = &output;
    setvbuf(stdout, NULL, _IOLBF, 1024);
    setvbuf(stderr, NULL, _IOLBF, 1024);

    const uint16_t *font = consoleGetDefault()->font.gfx;
    extern const char x64_order[];
    printf("versão: %s; ordem da memória: %s\n", VERSION, x64_order);
    Framebuffer screen;
    open_screen(&screen);
    exception_handler = catch_crash;
    speed_start();
    fps_start();
    options = options_load(OPTIONS_FILE);
    AppletOperationMode mode = appletGetOperationMode();
    docked = mode == AppletOperationMode_Console;
    use_options();
    use_language();
    profile_start(&GAME_IMAGE);
    pthread_attr_t attributes;
    pthread_attr_init(&attributes);
    pthread_attr_setstacksize(&attributes, 1 << 20);
    pthread_t thread;
    if (romfsInit() || pthread_create(&thread, &attributes, play, NULL)) {
        printf("PAROU: o programa não começou\n");
        atomic_store(&stopped, true);
    }

    const u64 began = armTicksToNs(armGetSystemTick());
    u64 saved = 0;
    int drawn = NOTHING; /* of the opening */
    bool image = false, text = false; /* what has the screen, and what was asked to have it */
    hidInitializeTouchScreen();
    bool touched = false;
    while (appletMainLoop()) {
        padUpdate(&pad);
        /* A finger on the screen, which the program does not use, marks in the log when something went wrong */
        HidTouchScreenState touch = {0};
        const bool touching = hidGetTouchScreenStates(&touch, 1) && touch.count;
        if (touching && !touched && !atomic_load(&stopped)) boot_mark();
        touched = touching;
        /* While it runs, each button alone is of the program */
        const u64 down = padGetButtonsDown(&pad), buttons = down ? padGetButtons(&pad) : 0;
        const u64 both = HidNpadButton_Plus | HidNpadButton_Minus, sticks = HidNpadButton_StickL | HidNpadButton_StickR;
        if ((buttons & both) == both || (atomic_load(&stopped) && buttons & HidNpadButton_Plus)) break;
        if ((buttons & sticks) == sticks) { /* for one that does not stop and does not go on */
            boot_report();
            text = !text;
        }
        const u64 now = armTicksToNs(armGetSystemTick());
        if (now - saved > 300000000) {
            save_output();
            saved = now;
        }
        static u64 told;
        if (!told) told = now;
        if (now - told > 15000000000 && !atomic_load(&stopped)) {
            boot_progress();
            speed_report();
            profile_report(drawing_frames(), FOLDER "/perfil.txt");
            told = now;
        }
        photos(now, buttons & HidNpadButton_Minus && buttons & HidNpadButton_StickL);
        const bool wanted = drawing_something() && !text && !atomic_load(&stopped);
        if (wanted != image) drawn = NOTHING; /* the screen is made again */
        if (wanted && !image) {
            framebufferClose(&screen);
            image = drawing_window(nwindowGetDefault());
            if (!image) open_screen(&screen);
        } else if (!wanted && image && drawing_window(NULL)) {
            image = false;
            open_screen(&screen);
        }
        const AppletOperationMode mode_now = appletGetOperationMode();
        if (mode_now != mode && (!image || drawing_window(nwindowGetDefault()))) { /* the screen is another one, and the resolution of it */
            mode = mode_now;
            docked = mode == AppletOperationMode_Console;
            use_options();
            if (menu.open) show_menu(font);
        }
        use_menu(down, buttons, image, font);
        if (image) {
            svcSleepThread(16000000);
            continue;
        }
        if (OPENING && !text && !atomic_load(&stopped)) drawn = show_opening(&screen, font, drawn, now - began);
        else {
            drawn = NOTHING;
            show_page(&screen, font, atomic_load(&stopped));
        }
    }
    if (menu.open) options_save(&options, OPTIONS_FILE);
    save_output();
    speed_end();
    host_pad_stop();
    host_sound_stop();
    if (image) drawing_window(NULL);
    else framebufferClose(&screen);
    if (!application) svcExitProcess(); /* the program's threads are still there: the loader cannot take it out of memory */
    return 0;
}
