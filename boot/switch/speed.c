/* SPDX-License-Identifier: GPL-2.0-or-later
 * How fast the video card works, out of the dock. The system has a list of modes, and an application may ask for one of
 * them: https://switchbrew.org/wiki/PPC_services. This is not an overclock: it is one of the modes of that list. The
 * processor and the memory stay as they are in the usual one, 0x20003, where the video card works at 307.2 MHz. In the dock
 * nothing changes. */
#include "speed.h"
#include <stdio.h>
#include <switch.h>

/* The processor at 1020 MHz and the memory at 1331.2 MHz in both: the video card at 460.8 MHz, and if refused at 384 MHz */
static const u32 handheld[] = {0x92220008, 0x00020004};
static u32 usual; /* 0: nothing was changed */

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

void speed_report(void) {
    u32 hz = 0;
    Result result = MAKERESULT(Module_Libnx, LibnxError_IncompatSysVer);
    if (hosversionAtLeast(8, 0, 0) && R_SUCCEEDED(result = clkrstInitialize())) {
        ClkrstSession session;
        if (R_SUCCEEDED(result = clkrstOpenSession(&session, PcvModuleId_GPU, 3))) {
            result = clkrstGetClockRate(&session, &hz);
            clkrstCloseSession(&session);
        }
        clkrstExit();
    }
    if (R_SUCCEEDED(result)) printf("velocidade: placa do Switch a %.1f MHz, %s\n", hz / 1e6, appletGetPerformanceMode() == ApmPerformanceMode_Boost ? "na TV" : "portátil");
    else printf("velocidade: não consegui ler (%#x)\n", result);
}

void speed_end(void) {
    if (usual) apmSetPerformanceConfiguration(ApmPerformanceMode_Normal, usual);
    usual = 0;
}
