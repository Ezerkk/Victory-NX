/* SPDX-License-Identifier: GPL-2.0-or-later
 * Included before each file of PS4 Core, which stays as it is: when it ends the process, only the program ends. */
#ifndef VICTORY_CORE_H
#define VICTORY_CORE_H
#ifdef _WIN32
#define _CRT_RAND_S /* runtime.c asks for it, but only before the first stdlib.h */
#endif
#include <stdlib.h>
#include <unistd.h>
#ifdef _WIN32
#include <process.h>
#endif
_Noreturn void boot_exit(int status);
#define exit(status) boot_exit(status)
#define _exit(status) boot_exit(status)
#ifdef __SWITCH__
#include "switch/core_switch.h"
#endif
#endif
