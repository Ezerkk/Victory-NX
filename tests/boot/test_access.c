/* SPDX-License-Identifier: GPL-2.0-or-later
 * boot/switch/access.h: the address of a store, from the code and the registers. The code comes from the assembler. */
#include "../check.h"
#include "../../boot/switch/access.h"
#include <stdio.h>

enum { DMB = 0xd5033bbf, DMB_ST = 0xd5033abf, DMB_LD = 0xd50339bf, STORE = 0xf9000841 /* str x1, [x2, 16] */, NOP = 0xd503201f };

int main(void) {
    uint64_t x[32] = {[2] = 0x1000, [3] = 0xffffffff00000010, [31] = 0x9000}, address;
    uint32_t uses;
    const struct { uint32_t code; uint64_t address; } stores[] = {
        {0xf9000841, 0x1010}, {0xb9001041, 0x1010}, {0x39000c41, 0x1003}, {0xf81f8041, 0xff8}, {0xf8008441, 0x1000}, {0xf8008c41, 0x1008},
        {0xf8236841, 0xffffffff00001010}, {0xf8237841, 0xfffffff800001080}, {0xb8235841, 0x1040}, {0xb823c841, 0x1010}, {0xa93f1041, 0xff0},
        {0x29011041, 0x1008}, {0xad011041, 0x1020}, {0x3d800841, 0x1020}, {0xfd000441, 0x1008}, {0xf90007e1, 0x9008}};
    for (int i = 0; i < (int)(sizeof stores / sizeof *stores); ++i) {
        CHECK(access_store(stores[i].code, x, &address, &uses));
        if (address != stores[i].address) printf("%#x: %#llx\n", stores[i].code, (unsigned long long)address);
        CHECK(address == stores[i].address);
    }
    const uint32_t others[] = {0xf9400841, 0x3dc00841, 0xb9800441, 0xf9802040, 0xa9401041, DMB, DMB_LD, 0x910020a2, 0x528000a1, 0x14000000, NOP};
    for (int i = 0; i < (int)(sizeof others / sizeof *others); ++i) CHECK(!access_store(others[i], x, &address, &uses));

    bool loads;
#define TRY(...) access_after_barrier((const uint32_t[]){__VA_ARGS__, NOP, NOP, NOP, NOP, NOP, NOP, NOP, NOP} + 4, x, &loads, &address)
    CHECK(TRY(NOP, NOP, NOP, NOP, DMB, STORE) && loads && address == 0x1010);
    CHECK(TRY(NOP, NOP, NOP, NOP, DMB_ST, STORE) && !loads && address == 0x1010);
    CHECK(TRY(NOP, NOP, NOP, DMB, STORE) && loads);                      /* stopped at the store */
    CHECK(TRY(NOP, NOP, DMB, STORE, 0x528000a1) && loads);               /* just after it */
    CHECK(TRY(NOP, NOP, NOP, NOP, DMB, 0x528000a1, STORE) && loads);     /* with something else between them */
    CHECK(!TRY(NOP, NOP, NOP, NOP, DMB, 0x910020a2, STORE));             /* which makes the address: it is not there yet */
    CHECK(TRY(NOP, NOP, NOP, 0x910020a2, DMB, STORE));                   /* now it is */
    CHECK(!TRY(NOP, NOP, DMB, 0xf8008441, NOP));                         /* it already changed its base */
    CHECK(!TRY(NOP, NOP, NOP, NOP, DMB, 0x14000000, STORE) && !TRY(NOP, NOP, NOP, NOP, DMB_LD, STORE) && !TRY(NOP, NOP, NOP, NOP, STORE, DMB, NOP));
    CHECK(!TRY(NOP, DMB, NOP, NOP, STORE));                              /* too far behind */
    puts("endereços das gravações: ok");
    return 0;
}
