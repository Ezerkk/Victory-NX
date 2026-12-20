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

void *host_reserve(size_t size) { return VirtualAlloc(NULL, size, MEM_RESERVE, PAGE_READWRITE); }
bool host_commit(void *start, size_t size) { return VirtualAlloc(start, size, MEM_COMMIT, PAGE_READWRITE) != NULL; }
void host_forget(void *start, size_t size) { memset(start, 0, size); } /* it stays with the process, for next time */

/* Nobody plays here. With BOTOES=1, X and OPTIONS are pressed by turns, to see the program go past its first screens. */
void host_pad(HostPad *pad) {
    static int playing = -1;
    if (playing < 0) { const char *wanted = getenv("BOTOES"); playing = wanted && *wanted == '1'; }
    const uint64_t time = now_ns() / 1000000;
    if (playing && time % 1000 < 150) pad->buttons |= time / 1000 % 4 == 3 ? PAD_OPTIONS : PAD_CROSS;
}

_Noreturn void boot_stopped(int status) {
    fflush(NULL);
    _exit(status < 0 ? 3 : status); /* the other threads are still running */
}

static LONG CALLBACK crashed(EXCEPTION_POINTERS *info) {
    const EXCEPTION_RECORD *record = info->ExceptionRecord;
    if (record->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || (!guest_context() && !gpu_here())) return EXCEPTION_CONTINUE_SEARCH;
    static char what[128];
    snprintf(what, sizeof what, "quebrou ao %s %#llx (código em %#llx)", record->ExceptionInformation[0] ? "escrever em" : "ler",
             (unsigned long long)record->ExceptionInformation[1],
             (unsigned long long)((uintptr_t)record->ExceptionAddress - (uintptr_t)GetModuleHandle(NULL)));
    boot_crash(what);
}

static void *watch(void *seconds) {
    Sleep((DWORD)(uintptr_t)seconds * 1000);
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
    pthread_t thread;
    pthread_create(&thread, NULL, watch, (void *)(uintptr_t)(count == 5 ? atoi(arguments[4]) : 60));
    const uint64_t result = boot_run();
    printf("o programa terminou: %llu\n", (unsigned long long)result);
    boot_report();
    boot_stopped((int)result & 0xff);
}
