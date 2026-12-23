/* SPDX-License-Identifier: GPL-2.0-or-later
 * The order in which things start follows src/probe.c of PS4 Core, by HayatoG. */
#include "devices.h"
#include "runtime.h"
#include "../src/victory_imports.h"
#include <inttypes.h>
#include <stdarg.h>

static const X64Image *image;
static uint8_t *memory;
/* What the program gets to call at its end: an address that is of no function, which x64_trap knows */
static const uint8_t exit_place[1];

uintptr_t runtime_tlg_resolve(const char *name) { /* the core asks each port for its own functions with this name */
    static bool ready;
    if (!ready) {
        ready = true;
        victory_set_commerce_status((int32_t(VICTORY_ABI *)(void))runtime_services_resolve("LR5cwFMMCVE#libSceNpCommerce"));
    }
    return victory_resolve(name);
}

static const char *known_name(const char *name) {
    const char *known = victory_import_name(name);
    return known ? known : runtime_import_name(name);
}

/* Says which files the program opens */
static int32_t (ABI *open_file)(const char *path, int32_t flags, uint32_t mode);
static ABI int32_t open_and_say(const char *path, int32_t flags, uint32_t mode) {
    const int32_t result = open_file(path, flags, mode);
    if (result >= 0) printf("arquivo: %s\n", path);
    return result;
}

static int find(const char *name, X64Native *native) {
    for (size_t i = 0; i < image->import_count; ++i) {
        const X64Import *import = &image->imports[i];
        if (strcmp(import->name, name)) continue;
        if (import->inside) return 0; /* the program brings its own C library */
        if (import->is_object) return (native->object = (void *)runtime_resolve(name, 1)) != NULL;
        break;
    }
    const char *known = known_name(name);
    if (known && !strcmp(known, "__tls_get_addr")) { native->translated = x64_tls_get_addr; return 1; }
    static const GuestExport *const tables[] = {guest_thread_exports, guest_memory_exports, guest_event_exports, guest_video_exports,
                                                guest_gnm_exports, guest_pad_exports, guest_audio_exports, guest_movie_exports};
    for (size_t i = 0; known && i < sizeof tables / sizeof *tables; ++i)
        for (const GuestExport *e = tables[i]; e->name; ++e)
            if (!strcmp(e->name, known)) { native->function = e->function; return 1; }
    native->function = (void (*)(void))runtime_resolve(name, 0);
    if (known && native->function && !strcmp(known, "sceKernelOpen")) {
        open_file = (int32_t (ABI *)(const char *, int32_t, uint32_t))native->function;
        native->function = (void (*)(void))open_and_say;
    }
    return native->function != NULL;
}

static void missing(const X64Import *import) {
    const char *known = known_name(import->name);
    printf("sem resposta: %s %s\n", import->name, known ? known : "");
}

bool boot_load(const Boot *boot) {
    image = boot->image;
    memory = host_reserve(image->size);
    if (!memory || !host_commit(memory, image->size)) return false;
    runtime_start(1);
    runtime_file_configure(boot->game, boot->user);
    runtime_savedata_configure("CUSA01593");
    const size_t absent = x64_image_load(image, memory, boot->bytes, find, missing);
    printf("programa '%s' em %p, %" PRIu64 " KiB, %zu imports, %zu sem resposta\n", image->name, (void *)memory, image->size >> 10,
           image->import_count, absent);
    if (image->parameters) runtime_set_procparam(memory + image->parameters);
    guest_thread_image(image, memory);
    return true;
}

static uint64_t start_time;
static uint64_t work(X64Ctx *ctx, void *unused) {
    (void)unused;
    const uint64_t base = (uintptr_t)memory;
    for (size_t i = 1; i < image->module_count; ++i) { /* 0 is the program, which starts itself */
        const X64Module *module = &image->modules[i];
        if (module->start == ~0ull) continue;
        printf("iniciando o módulo '%s'\n", module->name);
        const int result = (int)x64_call(ctx, base + module->start, 3, (const uint64_t[]){0, 0, 0});
        if (result) boot_stop("o módulo '%s' respondeu %d ao iniciar", module->name, result);
    }
    static struct { uint64_t count; const char *arguments[2]; } const parameters = {1, {"/app0/eboot.bin", NULL}};
    printf("entrando no programa\n");
    return x64_call(ctx, base + image->entry, 2, (const uint64_t[]){(uintptr_t)&parameters, (uintptr_t)exit_place});
}

uint64_t boot_run(void) {
    start_time = now_ns();
    const uint64_t result = guest_thread_main(work);
    devices_stop();
    return result;
}

/* Where a thread is: return addresses that are still in its stack, the newest first. Some may be old: nothing erases
 * them. They are inside of the image, so they say nothing without the program. */
static void describe(const X64Ctx *ctx) {
    enum { WORDS = 512, MOST = 12 };
    printf("  retornos:");
    int count = 0;
    for (int i = 0; i < WORDS && count < MOST; ++i) {
        const uint64_t at = ctx->rsp + 8 * (uint64_t)i;
        if (!(at & 0xfff) && i) break; /* the stack may end there */
        const uint64_t rva = X64_M64(at) - (uintptr_t)memory;
        if (rva < 6 || rva >= image->size) continue;
        const uint8_t *code = memory + rva;
        if (code[-5] != 0xe8 && code[-2] != 0xff && code[-3] != 0xff && code[-6] != 0xff) continue; /* not after a CALL */
        printf(" %" PRIx64, rva);
        ++count;
    }
    printf("\n  últimas funções do sistema:");
    const uint32_t size = sizeof ctx->recent / sizeof *ctx->recent;
    const uint32_t count_now = *(volatile const uint32_t *)&ctx->recent_count; /* once: the thread may be running */
    for (uint32_t i = count_now > size ? count_now - size : 0; i < count_now; ++i) {
        const char *name = image->imports[ctx->recent[i % size]].name, *known = known_name(name);
        printf(" %s", known ? known : name);
    }
    printf("\n");
}

void boot_progress(void) {
    printf("--- aos %llu s, %zu MiB usados\n", (unsigned long long)((now_ns() - start_time) / 1000000000), host_used() >> 20);
    video_report();
    gpu_report();
    audio_report();
    static uint64_t told;
    const uint64_t frames = video_frames();
    guest_thread_waits(frames - told);
    told = frames;
}
void boot_report(void) {
    if (!image) return;
    guest_memory_report();
    runtime_file_report();
    video_report();
    gpu_report();
    audio_report();
    movie_report();
    pad_report();
    census_report();
    guest_thread_report(describe);
    fflush(stdout);
}

_Noreturn void boot_stop(const char *format, ...) {
    va_list list;
    va_start(list, format);
    printf("PAROU: ");
    vprintf(format, list);
    printf("\n");
    va_end(list);
    boot_report();
    boot_stopped(-1);
}
_Noreturn void boot_crash(const char *what) {
    const char *device = gpu_here();
    boot_stop("%s%s%s", what, device ? ", na " : "", device ? device : "");
}

_Noreturn void boot_exit(int status) { /* exit and _exit of the core (core.h) */
    printf("o sistema encerrou o programa: %d\n", status);
    boot_report();
    boot_stopped(status);
}

/* A place of the program that has no translation: an import that no one has, an instruction, an address */
void x64_trap(X64Ctx *ctx, uint64_t address, const char *what) {
    if (address == (uintptr_t)exit_place) boot_exit((int)ctx->rdi);
    const char *known = strchr(what, '#') ? known_name(what) : NULL;
    if (address == ctx->image_base + image->size) boot_stop("função que ainda não existe: %s %s", what, known ? known : "");
    boot_stop("%s, em %" PRIx64, what, address - ctx->image_base);
}
