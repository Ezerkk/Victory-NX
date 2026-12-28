/* SPDX-License-Identifier: GPL-2.0-or-later
 * The conversation with SaltyNX, whose commands are the numbers below. The system lets an application have one session with a
 * port that has a name, and the one of libnx is with "sm:", which gives the services: it is closed, SaltyNX has its place for
 * some milliseconds, and it is opened again. So this is before there is any other thread, that could want a service.
 * Without SaltyNX nothing happens.
 * The start of the memory is of SaltyNX, which writes there all the time (FPS_START). It does not say so to who asks for a
 * place: the first who asks gets that one, and in the games of the shop that is itself, with one byte. Here it is the same. */
#include "fps_shared.h"
#include "../fps.h"
#include <stdatomic.h>
#include <stdio.h>
#include <switch.h>

enum { SALTY_END = 0, SALTY_RESERVE = 6, SALTY_MEMORY = 7, NOT_FOUND = 0xf201 };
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
        const u64 start = 1, size = sizeof(FpsBlock);
        u64 place = 0;
        result = serviceDispatchInOut(salty, SALTY_RESERVE, start, place);
        if (R_SUCCEEDED(result)) result = serviceDispatchInOut(salty, SALTY_RESERVE, size, place);
        if (R_SUCCEEDED(result) && (place % 4 || place < FPS_START || place > FPS_MEMORY - sizeof(FpsBlock))) result = MAKERESULT(Module_Libnx, LibnxError_BadInput);
        if (R_FAILED(result)) {
            shmemClose(&memory);
            return result;
        }
        block = fps_make((char *)all + place);
    }
    atomic_store(&shared, block);
    return 0;
}
void fps_start(void) {
    /* Not serviceCreate, which asks for something that SaltyNX takes for another command */
    Service salty = {.own_handle = 1};
    Result result = 0;
    smExit();
    for (int i = 0; i < 100; ++i) { /* until the other side of "sm:" is closed too, or who else talks to SaltyNX has ended */
        result = svcConnectToNamedPort(&salty.session, "SaltySD");
        if (R_SUCCEEDED(result) || result == NOT_FOUND) break;
        svcSleepThread(10000000);
    }
    if (R_SUCCEEDED(result)) {
        result = ask(&salty);
        serviceDispatch(&salty, SALTY_END); /* the answer is that the session ended */
        svcCloseHandle(salty.session);
    }
    Result services = 0;
    for (int i = 0; i < 1000 && R_FAILED(services = smInitialize()); ++i) svcSleepThread(10000000);
    if (R_FAILED(services)) printf("quadros por segundo: os serviços do sistema não voltaram (%#x)\n", services);
    if (R_SUCCEEDED(result)) puts("quadros por segundo: o Status Monitor pode ler");
    else if (result == NOT_FOUND) puts("quadros por segundo: sem o SaltyNX, o Status Monitor não tem de onde ler");
    else printf("quadros por segundo: o SaltyNX não deu a memória (%#x)\n", result);
}

void fps_shown(uint32_t width, uint32_t height) {
    static FpsClock clock;
    volatile FpsBlock *const block = atomic_load_explicit(&shared, memory_order_acquire);
    if (!block) return;
    static bool read, lost;
    if (!lost && block->magic != FPS_MAGIC) lost = true, puts("quadros por segundo: alguém escreveu por cima do bloco");
    if (!read && clock.last && !block->alive) read = true, puts("quadros por segundo: alguém está lendo");
    fps_size(block, width, height);
    fps_frame(block, &clock, armGetSystemTick(), armGetSystemTickFreq());
}
