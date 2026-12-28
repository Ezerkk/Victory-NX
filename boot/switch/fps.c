/* SPDX-License-Identifier: GPL-2.0-or-later
 * The conversation with SaltyNX, whose commands are the numbers below. It has one session at a time, for everyone, and may be
 * busy: this goes in a thread of its own, which ends when it has the memory. Without SaltyNX nothing happens. */
#include "fps_shared.h"
#include "../fps.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <switch.h>

enum { SALTY_END = 0, SALTY_RESERVE = 6, SALTY_MEMORY = 7, NOT_FOUND = 0xf201, TRIES = 50 };
static volatile FpsBlock *_Atomic shared;
static SharedMemory memory;

static Result ask(Service *salty) {
    Handle handle = INVALID_HANDLE;
    Result result = serviceDispatch(salty, SALTY_MEMORY, .out_handle_attrs = {SfOutHandleAttr_HipcCopy}, .out_handles = &handle);
    if (R_FAILED(result)) return result;
    shmemLoadRemote(&memory, handle, FPS_MEMORY, Perm_Rw);
    if (R_FAILED(result = shmemMap(&memory))) {
        shmemClose(&memory);
        return result;
    }
    void *const all = shmemGetAddr(&memory);
    volatile FpsBlock *block = fps_find(all);
    if (!block) {
        const u64 size = sizeof(FpsBlock);
        u64 place = 0;
        result = serviceDispatchInOut(salty, SALTY_RESERVE, size, place);
        if (R_SUCCEEDED(result) && (place % 4 || place > FPS_MEMORY - sizeof(FpsBlock))) result = MAKERESULT(Module_Libnx, LibnxError_BadInput);
        if (R_FAILED(result)) {
            shmemClose(&memory);
            return result;
        }
        block = fps_make((char *)all + place);
    }
    atomic_store(&shared, block);
    return 0;
}
static void *start(void *nothing) {
    /* Not serviceCreate, which asks for something that SaltyNX takes for another command */
    Service salty = {.own_handle = 1};
    Result result = 0;
    for (int i = 0; i < TRIES; ++i) {
        result = svcConnectToNamedPort(&salty.session, "SaltySD");
        if (R_SUCCEEDED(result) || result == NOT_FOUND) break;
        svcSleepThread(100000000);
    }
    if (R_SUCCEEDED(result)) {
        result = ask(&salty);
        serviceDispatch(&salty, SALTY_END); /* the answer is that the session ended */
        svcCloseHandle(salty.session);
    }
    if (R_SUCCEEDED(result)) puts("quadros por segundo: o Status Monitor pode ler");
    else if (result == NOT_FOUND) puts("quadros por segundo: sem o SaltyNX, o Status Monitor não tem de onde ler");
    else printf("quadros por segundo: o SaltyNX não deu a memória (%#x)\n", result);
    return nothing;
}
void fps_start(void) {
    pthread_t thread;
    if (!pthread_create(&thread, NULL, start, NULL)) pthread_detach(thread);
}

void fps_shown(void) {
    static FpsClock clock;
    volatile FpsBlock *const block = atomic_load_explicit(&shared, memory_order_acquire);
    if (block) fps_frame(block, &clock, armGetSystemTick(), armGetSystemTickFreq());
}
