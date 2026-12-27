/* SPDX-License-Identifier: GPL-2.0-or-later
 * Starts a translated program with the system's functions around it: PS4 Core (by HayatoG), what is in src/, and the
 * threads and the memory of this folder, which are the parts that depend on how the program was translated. */
#ifndef VICTORY_BOOT_H
#define VICTORY_BOOT_H
#include "x64image.h"
#include <stdbool.h>

typedef struct {
    const X64Image *image;
    const void *bytes; /* image.bin, only read while loading */
    const char *game;  /* folder with the program's own files, /app0 for it */
    const char *user;  /* folder for what it writes */
} Boot;

/* Loads the program and says in the log which imports no one has. False: there is no memory for it. */
bool boot_load(const Boot *boot);
/* Starts the modules, in order, and then the program, in a thread of its own. Gives what the program returned. Whatever
 * stops it goes to boot_stopped, from the thread where it happened. */
uint64_t boot_run(void);
/* The numbers of the program's threads, what each one waits for, and the last functions of the system it asked for */
void boot_report(void);
/* A few lines of it, for who calls from time to time */
void boot_progress(void);
double boot_seconds(void); /* since the program started */
void boot_mark(void); /* who plays saw or heard something wrong now, and says so in the log */
/* Writes the reason and the report, and calls boot_stopped */
_Noreturn void boot_stop(const char *format, ...) __attribute__((format(printf, 1, 2)));
/* A fault of the processor in a thread of the program */
_Noreturn void boot_crash(const char *what);

/* Ends the program's thread that calls, for a boot_stopped that wants to go on */
_Noreturn void guest_thread_leave(uint64_t result);

/* From who uses this: ends the program or the thread. `status`: the program's own, or -1 */
_Noreturn void boot_stopped(int status);
/* Memory of the system: addresses without memory behind them, zeros the first time each one is used, and giving it
 * back, after which it is zeros again */
void *host_reserve(size_t size);
bool host_commit(void *start, size_t size);
void host_forget(void *start, size_t size);
size_t host_used(void); /* bytes that something wrote, in parts of 2 MiB */
/* For the thread that calls, when it starts: where it may run, and what it can pass ahead of. `priority` is of the PS4,
 * from 256, the first, to 767, or 0 for the threads of this folder. Gives a number for host_thread_time. */
uint64_t host_thread(int priority, const char *name);
uint64_t host_thread_time(uint64_t thread); /* nanoseconds in a processor */
/* What is pressed now, with the PS4's numbers. `sticks`: left x and y, right x and y, 128 in the middle, 0 left or up */
enum { PAD_L3 = 2, PAD_R3 = 4, PAD_OPTIONS = 8, PAD_UP = 0x10, PAD_RIGHT = 0x20, PAD_DOWN = 0x40, PAD_LEFT = 0x80, PAD_L2 = 0x100, PAD_R2 = 0x200,
       PAD_L1 = 0x400, PAD_R1 = 0x800, PAD_TRIANGLE = 0x1000, PAD_CIRCLE = 0x2000, PAD_CROSS = 0x4000, PAD_SQUARE = 0x8000, PAD_TOUCH = 0x100000 };
typedef struct { uint32_t buttons; uint8_t sticks[4]; } HostPad;
void host_pad(HostPad *pad);
void host_pad_hold(bool held); /* the menu has the buttons: nothing is pressed for the program, until they are all let go */
void host_pad_stop(void); /* the program is ending: from now on nothing is pressed */
/* Two channels at 48 kHz, of one thread only. _play waits for room; the other two may be called at any time. */
bool host_sound_start(void); /* false: nobody plays here */
void host_sound_play(const int16_t *samples, uint32_t frames); /* up to 256 */
void host_sound_stop(void);

/* Inside of this folder: what is behind a name, or NULL */
typedef struct { const char *name; void (*function)(void); } GuestExport;
#define GUEST_EXPORT(name, function) {name, (void (*)(void))(function)}
extern const GuestExport guest_thread_exports[], guest_memory_exports[]; /* ended by a NULL name */
void guest_thread_image(const X64Image *image, uint8_t *memory);
/* Runs `work` in a new thread that has what the program's threads have, and waits for it */
uint64_t guest_thread_main(uint64_t (*work)(X64Ctx *ctx, void *argument));
/* The same, without waiting. False: it did not start. */
bool guest_thread_start(const char *name, uint64_t (*work)(X64Ctx *ctx, void *argument), void *argument);
X64Ctx *guest_context(void); /* of the thread that calls, or NULL */
void guest_thread_report(void (*describe)(const X64Ctx *ctx));
void guest_thread_waits(uint64_t frames); /* how long each one waited since the last time, for each of these frames */
void guest_thread_sent(void); /* who calls sent a frame to the video card */
bool guest_memory_has(const void *start, size_t size); /* it is all of the program */
bool guest_memory_cached(const void *at); /* the program asked for memory there that its processor reads well */
/* VIDEO: direct too, and not cached. COMMANDS and READ: direct, cached, and the video card read commands or something else in
 * the same page. OTHER: not of the program, or of its image */
enum { MEMORY_OTHER, MEMORY_DIRECT, MEMORY_VIDEO, MEMORY_FLEXIBLE, MEMORY_COMMANDS, MEMORY_READ };
void guest_memory_card_reads(uint64_t address, uint64_t size, bool commands); /* what stands for the video card reads this. From any thread */
int guest_memory_kind(uint64_t address);
bool guest_thread_stack(uint64_t *low, uint64_t *high); /* the one of the program, of who calls. false: it is not one of its threads */
void guest_memory_report(void);
#endif
