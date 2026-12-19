/* SPDX-License-Identifier: GPL-2.0-or-later
 * memory.c over an allocator with the limits seen on the console, in a smaller size. */
#include "check.h"
#include <stdint.h>
#include <string.h>

enum { MEBI = 1 << 20 };
static size_t budget, used, live;
static void *limited_malloc(size_t size) {
    if (size > 0x7fffffff || used + size > budget) return NULL;
    size_t *block = malloc(size + 16);
    if (!block) return NULL;
    block[0] = size; used += size; ++live;
    return (char *)block + 16;
}
static void limited_free(void *pointer) {
    size_t *block = (size_t *)((char *)pointer - 16);
    used -= block[0]; --live; free(block);
}
#define malloc limited_malloc
#define free limited_free
#include "../switch/memory.c"
#undef malloc
#undef free

int main(void) {
    static const size_t sizes[][2] = {{0, 0}, {MEBI - 1, 0}, {MEBI, 1}, {(size_t)101 * MEBI + 12345, 101}, {(size_t)255 * MEBI, 255}};
    for (unsigned i = 0; i < sizeof sizes / sizeof *sizes; ++i) {
        bool works = false;
        budget = sizes[i][0];
        CHECK_EQ(memory_free(&works) / MEBI, sizes[i][1]); CHECK(works); CHECK_EQ(used, 0); CHECK_EQ(live, 0);
    }
    puts("memory: ok"); return 0;
}
