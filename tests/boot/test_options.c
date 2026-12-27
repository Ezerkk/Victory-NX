/* SPDX-License-Identifier: GPL-2.0-or-later
 * The file with what who plays chooses: what is wrong in it changes nothing. And the menu that changes it. */
#include "menu.h"
#include <stdio.h>
#include <string.h>
#define CHECK(...) do { if (!(__VA_ARGS__)) { printf("opções: falhou na linha %d: %s\n", __LINE__, #__VA_ARGS__); return 1; } } while (0)

static bool reads(const char *text, bool good, int handheld, int docked, int anisotropy, int filter) {
    Options o = OPTIONS_START;
    return options_read(&o, text) == good && o.handheld == handheld && o.docked == docked && o.anisotropy == anisotropy && o.filter == filter;
}
int main(int count, char **arguments) {
    if (count != 2) return 2;
    CHECK(reads("", true, 720, 1080, 1, FILTER_BILINEAR));
    CHECK(reads("resolucao=1440\n", true, 720, 1080, 1, FILTER_BILINEAR)); /* the old one */
    CHECK(reads("resolucao_portatil=1080", true, 1080, 1080, 1, FILTER_BILINEAR));
    CHECK(reads("\xef\xbb\xbf# nota\r\n\r\n  resolucao_tv = 1440p \r\nanisotropico=16\r\nfiltro = fsr\r\n", true, 720, 1440, 16, FILTER_FSR));
    CHECK(reads("resolucao_tv=1440\nresolucao_tv=720\n", true, 720, 720, 1, FILTER_BILINEAR));
    CHECK(reads("resolucao_tv=10800\nanisotropico=3\nfiltro=\nfiltro\nresolucao_tvx=720\n=\n", false, 720, 1080, 1, FILTER_BILINEAR));
    CHECK(reads("outra=1\nanisotropico=4\n", false, 720, 1080, 4, FILTER_BILINEAR));
    remove(arguments[1]);
    CHECK(options_load(arguments[1]).docked == 1080); /* made here */
    Options wanted = {1440, 720, 8, FILTER_FSR, LANGUAGE_BRAZIL, 1};
    CHECK(options_save(&wanted, arguments[1]));
    const Options back = options_load(arguments[1]);
    CHECK(!memcmp(&back, &wanted, sizeof back));
    char small[20];
    CHECK(!options_write(&wanted, small, sizeof small));

    CHECK(reads("filtro=nitidez", true, 720, 1080, 1, FILTER_SHARP) && reads("filtro=sgsr", true, 720, 1080, 1, FILTER_SGSR));
    Options spoken = OPTIONS_START;
    CHECK(options_read(&spoken, "idioma=portugues\n") && spoken.language == 17);
    CHECK(!options_read(&spoken, "idioma=klingon\n") && spoken.language == 17);
    CHECK(!options_read(&spoken, "idioma=alemao\n") && spoken.language == 17); /* the menu had it */
    CHECK(!spoken.between && options_read(&spoken, "quadros_gerados = sim\n") && spoken.between && !options_read(&spoken, "quadros_gerados=talvez\n") && spoken.between && options_read(&spoken, "quadros_gerados=nao") && !spoken.between);
    CHECK(options_read(&spoken, "idioma = console\n") && spoken.language == LANGUAGE_CONSOLE);
    CHECK(options_language(17) == 17 && options_language(1) == 1 && options_language(9) == 17 && options_language(5) == 20 && options_language(14) == 20 && options_language(13) == 2 && options_language(3) == 1 && options_language(-1) == 1 && options_language(18) == 1);

    /* The menu: closed it does nothing; every value of every row, both ways */
    Menu menu = {0};
    Options o = OPTIONS_START;
    const Options start = o;
    CHECK(!menu_press(&menu, &o, MENU_RIGHT) && !memcmp(&o, &start, sizeof o));
    menu.open = true;
    static const int steps[OPTION_COUNT] = {3, 3, 5, FILTERS, 2, 5};
    for (int row = 0; row < OPTION_COUNT; ++row) {
        CHECK(menu.row == row);
        for (int i = 0; i < steps[row]; ++i) {
            CHECK(!i == !memcmp(&o, &start, sizeof o));
            CHECK(menu_press(&menu, &o, MENU_RIGHT));
        }
        CHECK(!memcmp(&o, &start, sizeof o));
        CHECK(menu_press(&menu, &o, MENU_LEFT) && memcmp(&o, &start, sizeof o));
        CHECK(menu_press(&menu, &o, MENU_RIGHT) && !memcmp(&o, &start, sizeof o));
        CHECK(!menu_press(&menu, &o, MENU_DOWN));
    }
    CHECK(menu.row == 0 && !menu_press(&menu, &o, MENU_UP) && menu.row == OPTION_COUNT - 1);
    static uint32_t pixels[PAGE_WIDTH * PAGE_HEIGHT];
    static uint16_t font[256 * GLYPH];
    for (int i = 0; i < 256 * GLYPH; ++i) font[i] = 0xffff; /* so what is written is seen */
    Page page = {pixels, font};
    for (int i = 0; i < 2 * OPTION_COUNT * 3 * 2; ++i) { /* every text stays inside, and all of it is opaque */
        menu.row = i % OPTION_COUNT;
        o = (Options){i & 1 ? 720 : 1440, i & 8 ? 720 : 1440, 16, i / OPTION_COUNT % FILTERS, (const int[]){LANGUAGE_CONSOLE, LANGUAGE_ENGLISH, LANGUAGE_FRENCH, LANGUAGE_BRAZIL, LANGUAGE_SPANISH}[i % 7 % 5], i & 1};
        menu.no_pack = i & 2;
        page_clear(&page);
        menu_draw(&menu, &o, i % 3, &page);
        for (int y = 0; y < PAGE_HEIGHT; ++y)
            for (int x = 0; x < PAGE_WIDTH; ++x) {
                const bool inside = x < MENU_WIDTH && y < MENU_HEIGHT, edge = inside && (x < 3 || y < 3 || x >= MENU_WIDTH - 3 || y >= MENU_HEIGHT - 3);
                const uint32_t c = pixels[y * PAGE_WIDTH + x];
                CHECK(inside ? c >> 24 == 255 : !c);
                CHECK(!edge || c == RGB(255, 150, 60));
            }
    }
    CHECK(!menu_press(&menu, &o, MENU_CLOSE | MENU_RIGHT) && !menu.open);
    puts("opções e menu: ok");
    return 0;
}
