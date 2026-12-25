/* SPDX-License-Identifier: GPL-2.0-or-later
 * The same program on the PC, to see where it stops without going to the console.
 *
 * NAME.exe IMAGE.bin GAME_FOLDER USER_FOLDER [SECONDS]      how long it may run, 60 if not said
 *
 * Ends with what the program gives, 3 if it stopped or 4 if the time ended: there it says what each thread was doing. */
#include "devices.h"
#include <process.h>
#include <pthread.h>
#include <stdio.h>
#include <windows.h>

extern const X64Image GAME_IMAGE;

static struct { char *start; size_t size; } regions[8];
static size_t region_count;
/* Below 1 TiB: the video card of the PS4 has addresses of 40 bits, and the programs throw away the rest. The Switch
 * has no more than 39. */
void *host_reserve(size_t size) {
    static uintptr_t next = 64ull << 30;
    for (; size <= (1ull << 40) - next; next += 64 << 20) {
        void *place = VirtualAlloc((void *)next, size, MEM_RESERVE | MEM_WRITE_WATCH, PAGE_READWRITE);
        if (!place) continue;
        if (region_count < sizeof regions / sizeof *regions) { regions[region_count].start = place; regions[region_count++].size = size; }
        return place;
    }
    return NULL;
}
bool host_commit(void *start, size_t size) { return VirtualAlloc(start, size, MEM_COMMIT, PAGE_READWRITE) != NULL; }
void host_forget(void *start, size_t size) { memset(start, 0, size); } /* it stays with the process, for next time */

size_t host_used(void) { /* Windows knows which pages were written */
    enum { PART = 2 << 20, PAGES = PART / 4096 };
    size_t used = 0;
    for (size_t i = 0; i < region_count; ++i)
        for (size_t at = 0; at < regions[i].size; at += PART) {
            void *written[PAGES];
            ULONG_PTR count = 1; /* one is enough */
            DWORD page;
            const size_t size = regions[i].size - at < PART ? regions[i].size - at : PART;
            if (!GetWriteWatch(0, regions[i].start + at, size, written, &count, &page) && count) used += PART;
        }
    return used;
}
uint64_t host_thread(int priority, const char *name) { (void)priority; (void)name; return GetCurrentThreadId(); }
uint64_t host_thread_time(uint64_t number) {
    FILETIME start, end, system, user;
    HANDLE thread = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, (DWORD)number);
    const bool good = thread && GetThreadTimes(thread, &start, &end, &system, &user);
    if (thread) CloseHandle(thread);
    return !good ? 0 : (((uint64_t)system.dwHighDateTime << 32 | system.dwLowDateTime) + ((uint64_t)user.dwHighDateTime << 32 | user.dwLowDateTime)) * 100;
}

bool host_sound_start(void) { return false; }
void host_sound_play(const int16_t *samples, uint32_t frames) { (void)samples; (void)frames; }
void host_sound_stop(void) {}

/* Nobody plays here. BOTOES says what to press, one for each second, and again from the start: X, O, Q and T are the
 * four on the right, U, D, L and R the directions, S is OPTIONS and any other one is nothing. BOTOES=1 is XXXS. */
void host_pad_stop(void) {}
void host_pad(HostPad *pad) {
    static const struct { char letter; uint32_t button; } letters[] = {
        {'X', PAD_CROSS}, {'O', PAD_CIRCLE}, {'Q', PAD_SQUARE}, {'T', PAD_TRIANGLE}, {'U', PAD_UP}, {'D', PAD_DOWN}, {'L', PAD_LEFT},
        {'R', PAD_RIGHT}, {'S', PAD_OPTIONS}};
    static uint64_t start;
    const char *wanted = getenv("BOTOES");
    if (!wanted || !*wanted) return;
    if (!strcmp(wanted, "1")) wanted = "XXXS";
    if (!start) start = now_ns();
    const uint64_t time = (now_ns() - start) / 1000000;
    if (time % 1000 >= 150) return;
    for (size_t i = 0; i < sizeof letters / sizeof *letters; ++i)
        if (wanted[time / 1000 % strlen(wanted)] == letters[i].letter) pad->buttons |= letters[i].button;
}

_Noreturn void boot_stopped(int status) {
    fflush(NULL);
    _exit(status < 0 ? 3 : status); /* the other threads are still running */
}

/* Work that may crash without taking the program along */
static _Thread_local bool trying;
typedef struct { void (*work)(void *); void *argument; } Try;
static _Noreturn void give_up(void) { ExitThread(1); }
static DWORD WINAPI try_thread(void *job) {
    trying = true;
    ((Try *)job)->work(((Try *)job)->argument);
    return 0;
}
bool host_try(void (*work)(void *), void *argument) {
    DWORD result = 1;
    HANDLE thread = CreateThread(NULL, 16 << 20, try_thread, &(Try){work, argument}, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL);
    if (!thread) return false;
    WaitForSingleObject(thread, INFINITE);
    GetExitCodeThread(thread, &result);
    CloseHandle(thread);
    return result == 0;
}

static LONG CALLBACK crashed(EXCEPTION_POINTERS *info) {
    const EXCEPTION_RECORD *record = info->ExceptionRecord;
    if (trying && (record->ExceptionCode == EXCEPTION_ACCESS_VIOLATION || record->ExceptionCode == EXCEPTION_ILLEGAL_INSTRUCTION ||
                   record->ExceptionCode == EXCEPTION_INT_DIVIDE_BY_ZERO)) {
        info->ContextRecord->Rsp = (info->ContextRecord->Rsp & ~15ull) - 40;
        info->ContextRecord->Rip = (uintptr_t)give_up;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    if (record->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || (!guest_context() && !gpu_here())) return EXCEPTION_CONTINUE_SEARCH;
    static char what[128];
    snprintf(what, sizeof what, "quebrou ao %s %#llx (código em %#llx)", record->ExceptionInformation[0] ? "escrever em" : "ler",
             (unsigned long long)record->ExceptionInformation[1],
             (unsigned long long)((uintptr_t)record->ExceptionAddress - (uintptr_t)GetModuleHandle(NULL)));
    boot_crash(what);
}

static void *watch(void *seconds) {
    enum { EACH = 15 };
    int left = (int)(uintptr_t)seconds;
    for (; left > EACH; left -= EACH) { Sleep(EACH * 1000); boot_progress(); }
    Sleep((DWORD)left * 1000);
    printf("o tempo acabou: %d segundos\n", (int)(uintptr_t)seconds);
    boot_report();
    boot_stopped(4);
}

int main(int count, char **arguments) {
    if (count != 4 && count != 5) { printf("uso: %s IMAGEM.bin PASTA_DO_JOGO PASTA_DO_USUARIO [SEGUNDOS]\n", arguments[0]); return 2; }
    SetConsoleOutputCP(CP_UTF8);
    FILE *file = fopen(arguments[1], "rb");
    void *bytes = malloc(GAME_IMAGE.size);
    if (!file || !bytes || fread(bytes, 1, GAME_IMAGE.size, file) != GAME_IMAGE.size) { printf("%s não serve\n", arguments[1]); return 2; }
    fclose(file);
    AddVectoredExceptionHandler(1, crashed);
    if (!boot_load(&(Boot){&GAME_IMAGE, bytes, arguments[2], arguments[3]})) { printf("sem memória\n"); return 2; }
    free(bytes);
    const char *measures = getenv("MEDIR"); /* the folder for the shaders */
    if (measures && *measures) census_start(measures);
    pthread_t thread;
    pthread_create(&thread, NULL, watch, (void *)(uintptr_t)(count == 5 ? atoi(arguments[4]) : 60));
    const uint64_t result = boot_run();
    printf("o programa terminou: %llu\n", (unsigned long long)result);
    boot_report();
    boot_stopped((int)result & 0xff);
}
