/* SPDX-License-Identifier: GPL-2.0-or-later
 * See core_switch.h. Files are the ones of libnx, which only know how to read and write where they are. */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <switch.h>
#include <sys/iosupport.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

ssize_t getrandom(void *buffer, size_t size, unsigned flags) { (void)flags; randomGet(buffer, size); return (ssize_t)size; }
FILE *core_fopen(const char *path, const char *mode) {
    static uint8_t bytes[64];
    if (strcmp(path, "/dev/urandom")) return fopen(path, mode);
    randomGet(bytes, sizeof bytes);
    return fmemopen(bytes, sizeof bytes, "rb");
}

int core_getrusage(int who, struct rusage *usage) {
    (void)who;
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    memset(usage, 0, sizeof *usage);
    usage->ru_utime = (struct timeval){now.tv_sec, now.tv_nsec / 1000};
    return 0;
}

/* The C library's structure ends where the one of core_switch.h has one more field */
struct with_offset { struct tm tm; long offset; };
struct tm *core_localtime(const time_t *time, struct tm *out) {
    struct tm utc, local;
    if (!localtime_r(time, &local) || !gmtime_r(time, &utc)) return NULL;
    int days = local.tm_yday - utc.tm_yday;
    if (local.tm_year != utc.tm_year) days = local.tm_year > utc.tm_year ? 1 : -1;
    memcpy(out, &local, sizeof local);
    ((struct with_offset *)out)->offset = ((days * 24L + local.tm_hour - utc.tm_hour) * 60 + local.tm_min - utc.tm_min) * 60;
    return out;
}

/* Each file has one position: who moves it for a moment does not let the others use it */
static pthread_mutex_t locks[16] = {[0 ... 15] = PTHREAD_MUTEX_INITIALIZER};
static pthread_mutex_t *lock_of(int file) { return &locks[(unsigned)file % 16]; }
#define LOCKED(type, call) \
    pthread_mutex_lock(lock_of(file)); \
    const type result = call; \
    pthread_mutex_unlock(lock_of(file)); \
    return result;
ssize_t core_read(int file, void *buffer, size_t size) { LOCKED(ssize_t, read(file, buffer, size)) }
ssize_t core_write(int file, const void *buffer, size_t size) { LOCKED(ssize_t, write(file, buffer, size)) }
off_t core_lseek(int file, off_t offset, int whence) { LOCKED(off_t, lseek(file, offset, whence)) }
static ssize_t at(int file, void *buffer, size_t size, off_t offset, bool writes) {
    const off_t before = lseek(file, 0, SEEK_CUR);
    if (before < 0 || lseek(file, offset, SEEK_SET) < 0) return -1;
    const ssize_t done = writes ? write(file, buffer, size) : read(file, buffer, size);
    const int error = errno;
    lseek(file, before, SEEK_SET);
    errno = error;
    return done;
}
ssize_t core_pread(int file, void *buffer, size_t size, off_t offset) { LOCKED(ssize_t, at(file, buffer, size, offset, false)) }
ssize_t core_pwrite(int file, const void *buffer, size_t size, off_t offset) { LOCKED(ssize_t, at(file, (void *)buffer, size, offset, true)) }

/* Here open() refuses folders. The core wants a number for one and then only asks what it is (fstat): the numbers come
 * from a device that has nothing else. */
static int folder_open(struct _reent *r, void *file, const char *path, int flags, int mode) {
    (void)flags; (void)mode;
    path = strchr(path, ':') + 1;
    if (!stat(path, file)) return 0;
    r->_errno = errno;
    return -1;
}
static int folder_close(struct _reent *r, void *file) { (void)r; (void)file; return 0; }
static int folder_fstat(struct _reent *r, void *file, struct stat *out) { (void)r; *out = *(struct stat *)file; return 0; }
static const devoptab_t folders = {.name = "pasta", .structSize = sizeof(struct stat), .open_r = folder_open,
                                   .close_r = folder_close, .fstat_r = folder_fstat};
static void __attribute__((constructor)) add_folders(void) { AddDevice(&folders); }

int core_open(const char *path, int flags, int mode) {
    const int known = O_ACCMODE | O_APPEND | O_CREAT | O_TRUNC | O_EXCL;
    if (!(flags & O_DIRECTORY)) {
        const int file = open(path, flags & known, mode);
        if (file >= 0) return file;
    }
    const int error = errno;
    struct stat what;
    if (stat(path, &what)) { if (!(flags & O_DIRECTORY)) errno = error; return -1; }
    if (!S_ISDIR(what.st_mode)) { errno = flags & O_DIRECTORY ? ENOTDIR : error; return -1; }
    if (flags & O_ACCMODE) { errno = EISDIR; return -1; }
    char name[1100];
    snprintf(name, sizeof name, "pasta:%s", path);
    return open(name, O_RDONLY);
}

int core_stat_in(const char *folder, const char *name, struct stat *out) {
    char path[1100];
    return (size_t)snprintf(path, sizeof path, "%s/%s", folder, name) < sizeof path ? stat(path, out) : -1;
}

int core_remove_tree(const char *path) {
    DIR *folder = opendir(path);
    if (!folder) return unlink(path);
    for (struct dirent *e; (e = readdir(folder));) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char child[1100];
        if ((size_t)snprintf(child, sizeof child, "%s/%s", path, e->d_name) < sizeof child) core_remove_tree(child);
    }
    closedir(folder);
    return rmdir(path);
}
