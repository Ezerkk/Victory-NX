/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "game.h"

PUBLIC _Thread_local uint64_t module_thread = 40;
PUBLIC int module_started;

PUBLIC int module_start(uint64_t size, const void *arguments) {
    module_started = 1 + (int)size + (arguments != 0);
    return 0;
}
