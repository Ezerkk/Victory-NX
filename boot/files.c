/* SPDX-License-Identifier: GPL-2.0-or-later
 * What the program reads from its files, and when, for the report. The sounds, the voices and the characters all come out
 * of a few big files, so only the place in the file tells one from another: whoever hears that something is missing can
 * compare the reads of that moment with the ones of when it was there. Only names of files and numbers leave from here. */
#include "devices.h"
#include "files.h"
#include <pthread.h>
#include <string.h>

enum { FILES = 64, RUNS = 48 };
typedef struct { bool open; char name[48]; int64_t at; } File;
typedef struct { char name[48]; int64_t start, end; double when; uint32_t reads; } Run; /* reads that follow one another */
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static File files[FILES];
static Run runs[RUNS];
static struct { uint32_t reads, runs, failed; uint64_t bytes, time, slowest; } period;

static int32_t (ABI *real_open)(const char *path, int32_t flags, uint32_t mode);
static int64_t (ABI *real_read)(int32_t file, void *buffer, uint64_t size);
static int64_t (ABI *real_seek)(int32_t file, int64_t offset, int32_t from);

static ABI int32_t open_file(const char *path, int32_t flags, uint32_t mode) {
    const int32_t result = real_open(path, flags, mode);
    if (result < 0) return result;
    printf("arquivo: %s\n", path);
    if (result < FILES) {
        const char *slash = strrchr(path, '/');
        pthread_mutex_lock(&lock);
        files[result] = (File){.open = true};
        snprintf(files[result].name, sizeof files[result].name, "%s", slash ? slash + 1 : path);
        pthread_mutex_unlock(&lock);
    }
    return result;
}
static ABI int64_t seek_file(int32_t file, int64_t offset, int32_t from) {
    const int64_t result = real_seek(file, offset, from);
    pthread_mutex_lock(&lock);
    if (result >= 0 && file >= 0 && file < FILES) files[file].at = result;
    pthread_mutex_unlock(&lock);
    return result;
}
static void note(File *f, int64_t got) { /* with the lock */
    Run *run = NULL;
    const uint32_t kept = period.runs < RUNS ? period.runs : RUNS;
    for (uint32_t i = 0; i < kept && !run; ++i) if (runs[i].end == f->at && !strcmp(runs[i].name, f->name)) run = &runs[i];
    if (!run) {
        if (period.runs++ >= RUNS) return;
        run = &runs[period.runs - 1];
        *run = (Run){.start = f->at, .when = boot_seconds()};
        memcpy(run->name, f->name, sizeof run->name);
    }
    run->end = f->at + got;
    ++run->reads;
}
static ABI int64_t read_file(int32_t file, void *buffer, uint64_t size) {
    const uint64_t before = now_ns();
    const int64_t got = real_read(file, buffer, size);
    const uint64_t time = now_ns() - before;
    pthread_mutex_lock(&lock);
    ++period.reads;
    period.time += time;
    if (time > period.slowest) period.slowest = time;
    if (got < 0) ++period.failed;
    else {
        period.bytes += (uint64_t)got;
        if (got && file >= 0 && file < FILES && files[file].open) {
            note(&files[file], got);
            files[file].at += got;
        }
    }
    pthread_mutex_unlock(&lock);
    return got;
}

void (*files_watch(const char *name, void (*function)(void)))(void) {
    if (!function) return function;
#define WATCH(import, real, ours) if (!strcmp(name, import)) { real = (__typeof__(real))function; return (void (*)(void))ours; }
    WATCH("sceKernelOpen", real_open, open_file)
    WATCH("sceKernelRead", real_read, read_file)
    WATCH("sceKernelLseek", real_seek, seek_file)
#undef WATCH
    return function;
}

void files_report(void) {
    static Run copy[RUNS];
    pthread_mutex_lock(&lock);
    const __typeof__(period) p = period;
    memcpy(copy, runs, sizeof copy);
    memset(&period, 0, sizeof period);
    pthread_mutex_unlock(&lock);
    if (!p.reads) return;
    printf("leituras: %u, %.2f MiB, %u com erro, %.1f ms em média, a mais lenta %.1f ms; %u trechos\n", p.reads, (double)p.bytes / (1 << 20), p.failed,
           (double)p.time / p.reads / 1e6, (double)p.slowest / 1e6, p.runs);
    const char *name = "";
    for (uint32_t i = 0; i < p.runs && i < RUNS; ++i) { /* when, from where and how many KiB */
        if (strcmp(name, copy[i].name)) printf("%s  de %s:", i ? "\n" : "", name = copy[i].name);
        printf(" %.1f s 0x%llx+%.0f", copy[i].when, (unsigned long long)copy[i].start, (double)(copy[i].end - copy[i].start) / 1024);
    }
    printf("\n");
}
