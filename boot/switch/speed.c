/* SPDX-License-Identifier: GPL-2.0-or-later
 * How fast the console works. The system has a list of modes, and an application may ask for one of them:
 * https://switchbrew.org/wiki/PPC_services. This is not an overclock: these are modes of that list. The usual one out of the
 * dock, 0x20003, has the processor at 1020 MHz, the video card at 307.2 and the memory at 1331.2. In the dock nothing changes,
 * where the memory is at 1600 anyway.
 * There is also one that games ask for while they load: the processor at 1785 MHz and the video card almost stopped. */
#include "speed.h"
#include <stdio.h>
#include <switch.h>

/* The processor at 1020 MHz in all: the video card at 460.8 MHz and the memory at 1600; the memory at 1331.2; and the video card at 384 */
static const u32 handheld[] = {0x92220007, 0x92220008, 0x00020004};
static u32 usual; /* 0: nothing was changed */
static _Atomic u32 loads, load_ms, load_hz; /* how many times and how long in the mode for loading, and the processor in the last one */
static bool refused;

void speed_start(void) {
    u32 before = 0;
    Result result = apmGetPerformanceConfiguration(ApmPerformanceMode_Normal, &before);
    if (R_FAILED(result)) {
        printf("velocidade: não consegui ler o modo (%#x); fica como estava\n", result);
        return;
    }
    for (size_t i = 0; i < sizeof handheld / sizeof *handheld; ++i) {
        u32 after = 0;
        result = apmSetPerformanceConfiguration(ApmPerformanceMode_Normal, handheld[i]);
        if (R_SUCCEEDED(result)) usual = before;
        apmGetPerformanceConfiguration(ApmPerformanceMode_Normal, &after);
        printf("velocidade: modo portátil era %#x, pedi %#x (resposta %#x), ficou %#x\n", before, handheld[i], result, after);
        if (after == handheld[i]) return;
    }
}

static Result clock_of(PcvModuleId module, u32 *hz) { /* with clkrst open */
    ClkrstSession session;
    Result result = clkrstOpenSession(&session, module, 3);
    if (R_FAILED(result)) return result;
    result = clkrstGetClockRate(&session, hz);
    clkrstCloseSession(&session);
    return result;
}

void speed_load(bool on) {
    static u64 since;
    if (refused) return;
    if (!on && since) {
        u32 hz = 0;
        if (hosversionAtLeast(8, 0, 0) && R_SUCCEEDED(clkrstInitialize())) {
            if (R_SUCCEEDED(clock_of(PcvModuleId_CpuBus, &hz))) load_hz = hz;
            clkrstExit();
        }
        load_ms += (u32)(armTicksToNs(armGetSystemTick() - since) / 1000000);
        ++loads;
    }
    const Result result = appletSetCpuBoostMode(on ? ApmCpuBoostMode_FastLoad : ApmCpuBoostMode_Normal);
    since = on ? armGetSystemTick() : 0;
    if (R_FAILED(result) && on) {
        printf("velocidade: o sistema recusou o modo de carregar (%#x)\n", result);
        since = 0;
        refused = true;
    }
}

void speed_report(void) {
    u32 processor = 0, card = 0, memory = 0;
    Result result = MAKERESULT(Module_Libnx, LibnxError_IncompatSysVer);
    if (hosversionAtLeast(8, 0, 0) && R_SUCCEEDED(result = clkrstInitialize())) {
        result = clock_of(PcvModuleId_GPU, &card);
        clock_of(PcvModuleId_CpuBus, &processor);
        clock_of(PcvModuleId_EMC, &memory);
        clkrstExit();
    }
    if (R_SUCCEEDED(result))
        printf("velocidade: placa do Switch a %.1f MHz, %s; processador a %.1f, memória a %.1f; %u vezes no modo de carregar, %.1f s, com o processador a %.1f\n", card / 1e6,
               appletGetPerformanceMode() == ApmPerformanceMode_Boost ? "na TV" : "portátil", processor / 1e6, memory / 1e6, loads, load_ms / 1e3, load_hz / 1e6);
    else printf("velocidade: não consegui ler (%#x)\n", result);
}

void speed_end(void) {
    appletSetCpuBoostMode(ApmCpuBoostMode_Normal);
    if (usual) apmSetPerformanceConfiguration(ApmPerformanceMode_Normal, usual);
    usual = 0;
}
