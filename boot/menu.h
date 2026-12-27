/* SPDX-License-Identifier: GPL-2.0-or-later
 * The menu over the game, with what options.h keeps. Portable: who has the screen gives it the buttons and shows its page. */
#ifndef VICTORY_MENU_H
#define VICTORY_MENU_H
#include "../switch/page.h"
#include "options.h"
enum { MENU_UP = 1, MENU_DOWN = 2, MENU_LEFT = 4, MENU_RIGHT = 8, MENU_CLOSE = 16 };
enum { MENU_COLUMNS = 58, MENU_ROWS = 7 + 2 * OPTION_COUNT, MENU_WIDTH = MENU_COLUMNS * GLYPH, MENU_HEIGHT = MENU_ROWS * LINE }; /* it is in the first corner of the page */
typedef struct {
    bool open;
    int row;    /* an Option */
    bool no_pack; /* the frames between two cannot be made: their file is not in the card */
} Menu;
/* The buttons that were pressed now. True: the options changed */
bool menu_press(Menu *menu, Options *options, unsigned pressed);
void menu_draw(const Menu *menu, const Options *options, bool docked, Page *page);
#endif
