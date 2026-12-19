/* SPDX-License-Identifier: GPL-2.0-or-later
 * Every system function the game imports has an answer in PS4 Core plus our files. Built by pc/.
 * The video functions are registered by the GPU start-up, so this opens a window for a moment and
 * needs a Vulkan device; with --no-gpu they are left out. */
#include "check.h"
#include "runtime.h"
#include "../src/victory_imports.h"
#include "gpu/tlggpu.h"
#include <string.h>

static const struct { const char *id, *name; int data; } imports[] = {
#define X(id, name, data) {id, name, data},
#include "all_imports.inc"
#undef X
};

/* Part of the loader (probe.c), which this test does not link. */
void runtime_restart(void) { abort(); }

static int video(const char *id) { return strstr(id, "#libSceGnmDriver") || strstr(id, "#libSceVideoOut"); }

int main(int argc, char **argv) {
    int gpu = !(argc > 1 && !strcmp(argv[1], "--no-gpu"));
    tlggpu_register_kernel();
    runtime_start(1);
    TlgGpuConfig config = {"Victory-Nx", "CUSA01593", ".", 0, 0, 640, 360};
    if (gpu) CHECK_EQ(tlggpu_init(&config), 0);
    size_t n = sizeof imports / sizeof *imports, missing = 0, ours = 0, skipped = 0;
    for (size_t i = 0; i < n; ++i) {
        if (!gpu && video(imports[i].id)) { ++skipped; continue; }
        uintptr_t address = runtime_resolve(imports[i].id, imports[i].data);
        if (!address) { printf("sem solucao: %s (%s)\n", imports[i].name, imports[i].id); ++missing; }
        else if (address == victory_resolve(imports[i].id)) ++ours;
    }
    printf("imports do sistema: %zu, sem solucao: %zu, nossos: %zu, nao conferidos: %zu\n", n, missing, ours, skipped);
    CHECK_EQ(missing, 0); CHECK_EQ(ours, 47);
    fflush(stdout);
    _Exit(0); /* the GPU threads are running */
}
