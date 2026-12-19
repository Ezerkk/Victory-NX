/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef VICTORY_MEMORY_H
#define VICTORY_MEMORY_H
#include <stdbool.h>
#include <stddef.h>

/* How much malloc can really give, in all, to the nearest MiB: takes everything, writes to every page,
 * reads it back and frees it. One block is not enough to know: newlib refuses any of 2 GiB or more.
 * Call it while nothing else is running. */
size_t memory_free(bool *works);
#endif
