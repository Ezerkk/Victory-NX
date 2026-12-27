/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "menu.h"
#include <stdio.h>

bool menu_press(Menu *menu, Options *options, unsigned pressed) {
    if (!menu->open) return false;
    if (pressed & MENU_CLOSE) {
        menu->open = false;
        return false;
    }
    if (pressed & MENU_UP) menu->row = (menu->row + OPTION_COUNT - 1) % OPTION_COUNT;
    if (pressed & MENU_DOWN) menu->row = (menu->row + 1) % OPTION_COUNT;
    const int by = !!(pressed & MENU_RIGHT) - !!(pressed & MENU_LEFT);
    if (by) options_step(options, (Option)menu->row, by);
    return by != 0;
}

static const char *language(int which) {
    switch (which) {
    case LANGUAGE_BRAZIL: return "Português (BR)";
    case LANGUAGE_ENGLISH: return "Inglês";
    case LANGUAGE_SPANISH: return "Espanhol";
    case LANGUAGE_FRENCH: return "Francês";
    default: return "Do console";
    }
}
static void fill(Page *page, int x, int y, int width, int height, uint32_t color) {
    for (int j = y; j < y + height; ++j)
        for (int i = x; i < x + width; ++i) page->pixels[j * PAGE_WIDTH + i] = color;
}
static const char *about(const Menu *menu, const Options *options, bool docked) {
    const int lines = docked ? options->docked : options->handheld, screen = docked ? 1080 : 720;
    switch (menu->row) {
    case OPTION_HANDHELD: return options->handheld > 720 ? "Imagem melhor, mas pesa: só com a placa acelerada." : "A tela do console tem 720 linhas.";
    case OPTION_DOCKED: return options->docked > 1080 ? "Imagem melhor, mas pesa: só com a placa acelerada." : "Usada quando o console está na dock.";
    case OPTION_ANISOTROPY: return "Chão e paredes vistos de lado ficam mais nítidos.";
    case OPTION_BETWEEN:
        if (menu->no_pack) return "Falta o arquivo limitlessnx-network.pack na pasta.";
        return options->between ? "60 por segundo: um calculado entre cada dois do jogo." : "Só os quadros do jogo, que são 30 por segundo.";
    case OPTION_LANGUAGE: return "Vale na próxima vez que você abrir o jogo.";
    default:
        if (options->filter == FILTER_BILINEAR) return "Bilinear: a imagem só é ajustada à tela.";
        if (lines > screen) return "Sem efeito agora: a imagem é maior que a tela.";
        if (lines == screen) return "Agora só realça os detalhes: a imagem é igual à tela.";
        return options->filter == FILTER_SHARP ? "Nitidez: ajusta à tela e realça os detalhes." : options->filter == FILTER_SGSR ? "SGSR: contornos mais nítidos, em uma etapa só." : "FSR: contornos mais nítidos, em três etapas.";
    }
}
void menu_draw(const Menu *menu, const Options *options, bool docked, Page *page) {
    static const char *const names[OPTION_COUNT] = {"Resolução no portátil", "Resolução na TV", "Filtro anisotrópico", "Filtro da imagem", "Quadros gerados", "Idioma do jogo"};
    static const char *const filters[FILTERS] = {"Bilinear", "Nitidez", "SGSR", "FSR 1"};
    const uint32_t back = RGB(16, 18, 30), line = RGB(255, 150, 60), light = RGB(240, 240, 250), dim = RGB(150, 155, 175);
    fill(page, 0, 0, MENU_WIDTH, MENU_HEIGHT, line);
    fill(page, 3, 3, MENU_WIDTH - 6, MENU_HEIGHT - 6, back);
    page_text(page, 2, 1, line, "Victory-Nx: opções");
    for (int i = 0; i < OPTION_COUNT; ++i) {
        const int row = 3 + 2 * i;
        const bool here = i == menu->row;
        char value[32];
        if (i == OPTION_FILTER) snprintf(value, sizeof value, "%s", filters[options->filter]);
        else if (i == OPTION_BETWEEN) snprintf(value, sizeof value, "%s", options->between ? "Sim" : "Não");
        else if (i == OPTION_LANGUAGE) snprintf(value, sizeof value, "%s", language(options->language));
        else if (i == OPTION_ANISOTROPY && options->anisotropy == 1) snprintf(value, sizeof value, "Do jogo");
        else snprintf(value, sizeof value, i == OPTION_ANISOTROPY ? "%dx" : "%dp", i == OPTION_ANISOTROPY ? options->anisotropy : i == OPTION_DOCKED ? options->docked : options->handheld);
        if (here) fill(page, GLYPH, row * LINE - 6, MENU_WIDTH - 2 * GLYPH, LINE + 4, RGB(60, 62, 100));
        page_text(page, 2, row, here ? light : dim, names[i]);
        if (i == (docked ? OPTION_DOCKED : OPTION_HANDHELD)) page_text(page, 25, row, line, "(agora)");
        if (here) page_text(page, 35, row, line, "<"), page_text(page, 53, row, line, ">");
        page_text(page, 38, row, here ? light : dim, value);
    }
    page_text(page, 2, 3 + 2 * OPTION_COUNT, light, about(menu, options, docked));
    page_text(page, 2, 5 + 2 * OPTION_COUNT, dim, "Direcionais: escolher e mudar    B: salvar e fechar");
}
