/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "x64image.h"

size_t x64_image_load(const X64Image *image, uint8_t *memory, const void *bytes, int (*find)(const char *name, X64Native *native),
                      void (*missing)(const X64Import *import)) {
    size_t absent = 0;
    memcpy(memory, bytes, image->size);
    for (size_t i = 0; i < image->relocation_count; ++i)
        X64_M64(memory + image->relocations[i].place) = (uint64_t)(uintptr_t)memory + image->relocations[i].value;
    for (size_t i = 0; i < image->import_count; ++i) {
        const X64Import *import = &image->imports[i];
        X64Native *native = &image->natives[i];
        memset(native, 0, sizeof *native);
        const int found = find && find(import->name, native);
        if (found || import->inside) continue;
        ++absent;
        if (missing) missing(import);
    }
    for (size_t i = 0; i < image->object_count; ++i) {
        const X64ObjectPlace *place = &image->objects[i];
        const void *object = image->natives[place->import].object;
        /* One that does not exist stays at 0, so that using it stops there */
        X64_M64(memory + place->place) = object ? (uint64_t)(uintptr_t)object + (uint64_t)place->addend : 0;
    }
    return absent;
}

uint64_t x64_image_find(const X64Image *image, const char *name) {
    size_t low = 0, high = image->export_count; /* sorted by name */
    while (low < high) {
        const size_t middle = low + (high - low) / 2;
        const int order = strcmp(image->exports[middle].name, name);
        if (order == 0) return image->exports[middle].rva;
        if (order < 0) low = middle + 1;
        else high = middle;
    }
    return 0;
}

/* FS:0 is at the end of the variables and has its own address; FS:8, which the system uses on the PS4 for its table
 * of modules, has here the image, for x64_tls_get_addr. */
void x64_image_thread(const X64Image *image, uint8_t *memory, X64Ctx *ctx, void *tls, void *stack_end) {
    const uint64_t pointer = (uint64_t)(uintptr_t)tls + image->tls_size;
    memset(tls, 0, (size_t)image->tls_size + X64_TLS_HEAD);
    for (size_t i = 0; i < image->module_count; ++i) {
        const X64Module *m = &image->modules[i];
        if (m->tls_size) memcpy((void *)(uintptr_t)(pointer - m->tls_below), memory + m->tls, m->tls_filled);
    }
    X64_M64(pointer) = pointer;
    X64_M64(pointer + 8) = (uint64_t)(uintptr_t)image;
    memset(ctx, 0, sizeof *ctx);
    ctx->mxcsr = X64_MXCSR_PS4;
    x64_fpu_reset(ctx);
    ctx->fs_base = pointer;
    ctx->image_base = (uint64_t)(uintptr_t)memory;
    ctx->functions = image->functions;
    ctx->function_count = *image->function_count;
    ctx->rsp = ((uint64_t)(uintptr_t)stack_end & ~15ull) - 16; /* what x64_call_native reads of the first function */
}

uint64_t x64_call(X64Ctx *ctx, uint64_t address, int count, const uint64_t *arguments) {
    uint64_t *const registers[] = {&ctx->rdi, &ctx->rsi, &ctx->rdx, &ctx->rcx, &ctx->r8, &ctx->r9};
    const uint64_t rsp = ctx->rsp;
    for (int i = 0; i < count && i < 6; ++i) *registers[i] = arguments[i];
    ctx->rsp = (rsp & ~15ull) - 8; /* aligned before the return address, which nothing uses */
    X64_M64(ctx->rsp) = 0;
    X64_ORDER_ALL();
#ifdef X64_WATCH
    const uint64_t before = ctx->truth.rsp;
    ctx->truth.rdi = ctx->rdi; ctx->truth.rsi = ctx->rsi; ctx->truth.rdx = ctx->rdx;
    ctx->truth.rcx = ctx->rcx; ctx->truth.r8 = ctx->r8; ctx->truth.r9 = ctx->r9;
    ctx->truth.rsp = ctx->rsp;
#endif
    x64_dispatch(ctx, address);
    ctx->rsp = rsp;
#ifdef X64_WATCH
    ctx->truth.rsp = before;
#endif
    return ctx->rax;
}

/* Both conventions give integers and floats registers of their own, in order. x86 has 6 for integers and ARM 8: the
 * 7th and the 8th are on the guest's stack, after the return address. */
#ifdef __aarch64__
void x64_native_call(void (*function)(void), uint64_t *integers, X64Half *floats);
__asm__(".text\n.align 2\n.global x64_native_call\n.type x64_native_call, %function\nx64_native_call:\n"
        "stp x29, x30, [sp, #-32]!\n mov x29, sp\n stp x19, x20, [sp, #16]\n"
        "mov x16, x0\n mov x19, x1\n mov x20, x2\n"
        "ldp q0, q1, [x20]\n ldp q2, q3, [x20, #32]\n ldp q4, q5, [x20, #64]\n ldp q6, q7, [x20, #96]\n"
        "ldp x0, x1, [x19]\n ldp x2, x3, [x19, #16]\n ldp x4, x5, [x19, #32]\n ldp x6, x7, [x19, #48]\n"
        "blr x16\n str x0, [x19]\n str d0, [x20]\n"
        "ldp x19, x20, [sp, #16]\n ldp x29, x30, [sp], #32\n ret\n.size x64_native_call, . - x64_native_call\n");
#else
typedef struct { uint64_t integer; double number; } Result; /* in RAX and XMM0 */
typedef X64_NATIVE Result (*Native)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, double, double, double, double,
                                    double, double, double, double, uint64_t, uint64_t);
static void x64_native_call(void (*function)(void), uint64_t *i, X64Half *f) {
    const Result r = ((Native)function)(i[0], i[1], i[2], i[3], i[4], i[5], f[0].f64[0], f[1].f64[0], f[2].f64[0], f[3].f64[0],
                                        f[4].f64[0], f[5].f64[0], f[6].f64[0], f[7].f64[0], i[6], i[7]);
    i[0] = r.integer;
    f[0].f64[0] = r.number;
}
#endif

void x64_call_native(X64Ctx *ctx, void (*function)(void)) {
    uint64_t integers[8] = {ctx->rdi, ctx->rsi, ctx->rdx, ctx->rcx, ctx->r8, ctx->r9, X64_M64(ctx->rsp + 8), X64_M64(ctx->rsp + 16)};
    X64Half floats[8];
    for (int i = 0; i < 8; ++i) floats[i] = ctx->vec[i].half[0];
    x64_native_call(function, integers, floats);
    ctx->rax = integers[0];
    ctx->vec[0].half[0] = floats[0];
}

void x64_call_import(X64Ctx *ctx, const X64Image *image, uint32_t number) {
    const X64Import *import = &image->imports[number];
    const X64Native *native = &image->natives[number];
    ctx->recent[ctx->recent_count++ % (sizeof ctx->recent / sizeof *ctx->recent)] = number;
    if (!native->function && !native->translated) {
        if (import->guest) import->guest(ctx); /* its RET takes the return address */
        else x64_trap(ctx, ctx->image_base + image->size, import->name);
        return;
    }
    X64_ORDER_ALL();
#ifdef X64_WATCH
    x64_watch_arguments(ctx, number, import->name);
#endif
    if (native->translated) native->translated(ctx);
    else x64_call_native(ctx, native->function);
    X64_ORDER_LOADS();
    ctx->rsp += 8;
#ifdef X64_WATCH
    ctx->truth.rsp += 8;
    ctx->truth.rax = ctx->rax;
    ctx->truth.v0 = ctx->vec[0].half[0].v;
#endif
}

void x64_tls_get_addr(X64Ctx *ctx) {
    const uint64_t module = X64_M64(ctx->rdi), offset = X64_M64(ctx->rdi + 8); /* from 1 */
    const X64Image *image = (const X64Image *)(uintptr_t)X64_M64(ctx->fs_base + 8);
    if (module - 1 >= image->module_count) x64_trap(ctx, ctx->rdi, "variável de thread de um módulo que não existe");
    else ctx->rax = ctx->fs_base - image->modules[module - 1].tls_below + offset;
}
