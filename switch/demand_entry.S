// SPDX-License-Identifier: GPL-2.0-or-later
// Comes before libnx's exception entry (linked with --wrap=__libnx_exception_entry). Adapted from
// switch/source/lazy_mem_entry.s of OlympusPort, by KaueSantosOFC; this one keeps v0-v31 whole.
//
// The kernel arrives with x0 = description and x1 = information, where it saved x0-x8, lr, sp and pc. All the
// other registers are still the program's. It handles one exception at a time, so one stack is enough.

#define GENERAL 112
#define VECTORS 512
#define FRAME (GENERAL + VECTORS + 16)

.macro vectors op
    \op q0, q1, [x9, #0]
    \op q2, q3, [x9, #32]
    \op q4, q5, [x9, #64]
    \op q6, q7, [x9, #96]
    \op q8, q9, [x9, #128]
    \op q10, q11, [x9, #160]
    \op q12, q13, [x9, #192]
    \op q14, q15, [x9, #224]
    \op q16, q17, [x9, #256]
    \op q18, q19, [x9, #288]
    \op q20, q21, [x9, #320]
    \op q22, q23, [x9, #352]
    \op q24, q25, [x9, #384]
    \op q26, q27, [x9, #416]
    \op q28, q29, [x9, #448]
    \op q30, q31, [x9, #480]
.endm

.macro generals op
    \op x0, x1, [sp, #0]
    \op x9, x10, [sp, #16]
    \op x11, x12, [sp, #32]
    \op x13, x14, [sp, #48]
    \op x15, x16, [sp, #64]
    \op x17, x18, [sp, #80]
    \op x29, x30, [sp, #96]
.endm

    .section .text.__wrap___libnx_exception_entry, "ax", %progbits
    .global __wrap___libnx_exception_entry
    .type __wrap___libnx_exception_entry, %function
    .align 2
__wrap___libnx_exception_entry:
    adrp x2, demand_stack_top
    add x2, x2, :lo12:demand_stack_top
    mov x3, sp
    mov sp, x2
    str x3, [sp, #-16]!
    sub sp, sp, #FRAME
    generals stp
    add x9, sp, #GENERAL
    vectors stp
    mrs x10, fpcr
    mrs x11, fpsr
    str x10, [sp, #(GENERAL + VECTORS)]
    str x11, [sp, #(GENERAL + VECTORS + 8)]

    bl demand_exception
    and w2, w0, #0xff

    ldr x10, [sp, #(GENERAL + VECTORS)]
    ldr x11, [sp, #(GENERAL + VECTORS + 8)]
    msr fpcr, x10
    msr fpsr, x11
    add x9, sp, #GENERAL
    vectors ldp
    generals ldp
    add sp, sp, #FRAME
    ldr x3, [sp]
    mov sp, x3                  // the kernel's stack again
    cbz w2, 1f
    mov w0, wzr
    svc 0x28                    // svcReturnFromException: the access is tried again
1:  b __real___libnx_exception_entry
    .size __wrap___libnx_exception_entry, . - __wrap___libnx_exception_entry

    .section .bss.demand_stack, "aw", %nobits
    .align 4
demand_stack:
    .space 0x8000
demand_stack_top:
