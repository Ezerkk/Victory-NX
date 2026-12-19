/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "memory.h"
#include <stdint.h>
#include <stdlib.h>

enum { PAGE_WORDS = 4096 / sizeof(uintptr_t) };
typedef struct Block { struct Block *next; size_t size; } Block;

size_t memory_free(bool *works) {
    Block *blocks = NULL;
    size_t total = 0;
    for (size_t size = (size_t)1 << 30; size >= (size_t)1 << 20; size /= 2)
        for (Block *block; (block = malloc(size)) != NULL; total += size) {
            *block = (Block){blocks, size};
            blocks = block;
        }
    /* Each page keeps its own address, so two pages that share memory are noticed too. The first page of a
     * block has the header, and stays out. */
    for (Block *block = blocks; block; block = block->next) {
        volatile uintptr_t *words = (volatile uintptr_t *)block;
        for (size_t i = PAGE_WORDS; i < block->size / sizeof *words; i += PAGE_WORDS) words[i] = (uintptr_t)&words[i];
    }
    *works = true;
    while (blocks) {
        Block *next = blocks->next;
        volatile uintptr_t *words = (volatile uintptr_t *)blocks;
        for (size_t i = PAGE_WORDS; i < blocks->size / sizeof *words; i += PAGE_WORDS)
            if (words[i] != (uintptr_t)&words[i]) *works = false;
        free(blocks);
        blocks = next;
    }
    return total;
}
