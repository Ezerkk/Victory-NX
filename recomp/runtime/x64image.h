/* SPDX-License-Identifier: GPL-2.0-or-later
 * The translated program in memory: its bytes, what depends on its address, what it imports and the variables of each
 * thread. recomp.py writes one X64Image for each program, with the modules linked to it. */
#ifndef VICTORY_X64IMAGE_H
#define VICTORY_X64IMAGE_H
#include "x64ctx.h"

/* A C function that the program calls: the convention of x86-64 outside of Windows, and the usual one on ARM */
#ifdef __x86_64__
#define X64_NATIVE __attribute__((sysv_abi))
#else
#define X64_NATIVE
#endif

/* What is behind an import. One of the three, or none: then calling it stops the program with its name.
 * `function`: see x64_call_native. `translated` works on the registers itself, for the functions that the other cannot
 * call, and does not touch the return address. `object` is data. */
typedef struct {
    void (*function)(void);
    X64Func translated;
    void *object;
} X64Native;

/* `guest`: the same function in one of the modules, for when there is no other, or NULL. `inside`: one of them has it,
 * function or object */
typedef struct { const char *name; X64Func guest; int is_object, inside; } X64Import; /* name: "NID#library" */
typedef struct { uint64_t place, value; } X64Place;                            /* at `place`, the address of `value` */
typedef struct { uint64_t place; uint32_t import; int64_t addend; } X64ObjectPlace;
typedef struct { const char *name; uint64_t rva; } X64Export;
typedef struct {
    const char *name;
    uint64_t base, start, stop;                    /* `start` and `stop`: functions to call, or ~0 */
    uint64_t tls, tls_filled, tls_size, tls_below; /* each thread's variables: initial bytes, and how far below FS:0 */
} X64Module;

typedef struct {
    const char *name;
    uint64_t size, entry, parameters; /* `parameters`: the PS4's process parameters, or 0 */
    const X64Function *functions;
    const size_t *function_count;
    const X64Place *relocations;
    const X64ObjectPlace *objects;
    const X64Import *imports;
    X64Native *natives; /* filled by x64_image_load */
    const X64Module *modules;
    const X64Export *exports;
    size_t relocation_count, object_count, import_count, module_count, export_count;
    uint64_t tls_size, tls_align;
} X64Image;

/* Puts the image in memory of image->size bytes. `bytes`: the image.bin of recomp.py. `find` says what is behind an
 * import, and may say nothing (return 0). Returns how many imports no one has; each one goes to `missing`, if any. */
size_t x64_image_load(const X64Image *image, uint8_t *memory, const void *bytes, int (*find)(const char *name, X64Native *native),
                      void (*missing)(const X64Import *import));
/* rva of what a module exports, or 0 */
uint64_t x64_image_find(const X64Image *image, const char *name);

/* A context ready to run in a thread. `tls`: image->tls_size + X64_TLS_HEAD bytes aligned to image->tls_align, which
 * this fills with the thread's variables. `stack_end` is just after the stack. */
enum { X64_TLS_HEAD = 64 };
void x64_image_thread(const X64Image *image, uint8_t *memory, X64Ctx *ctx, void *tls, void *stack_end);

/* Calls a function of the program with up to 6 integers or pointers, inside or outside of a native function. Outside,
 * between x64_enter and x64_leave. */
uint64_t x64_call(X64Ctx *ctx, uint64_t address, int count, const uint64_t *arguments);

/* Calls a C function with the arguments that the registers and the stack have: up to 8 integers or pointers and 8
 * floats, in any order, and it may be variadic. What it gives goes to RAX and to the low half of XMM0. Structures by
 * value, vectors, long double and more arguments need a function of the other kind. */
void x64_call_native(X64Ctx *ctx, void (*function)(void));

/* Where the calls to imports go: from the code written by recomp.py */
void x64_call_import(X64Ctx *ctx, const X64Image *image, uint32_t number);

/* __tls_get_addr, which the modules import from the system: give it as `translated` */
void x64_tls_get_addr(X64Ctx *ctx);
#endif
