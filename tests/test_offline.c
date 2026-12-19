/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "check.h"
#include "../src/victory_imports.h"
#include <string.h>

#define SIGNED_OUT ((int32_t)0x80550006)
#define CD(n) ((int32_t)(0x80B80000u | (n)))
#define FN(type, id) ((type)victory_resolve(id))
typedef int32_t (VICTORY_ABI *F0)(void);
typedef int32_t (VICTORY_ABI *F1)(const void *);
typedef int32_t (VICTORY_ABI *FI)(int32_t);
typedef int32_t (VICTORY_ABI *FIP)(int32_t, void *);
typedef int32_t (VICTORY_ABI *FPP)(const void *, void *);
typedef int32_t (VICTORY_ABI *FIPP)(int32_t, const void *, void *);
static int32_t VICTORY_ABI running(void) { return 2; }
static int32_t VICTORY_ABI finished(void) { return 3; }

int main(void) {
    /* ErrorDialog: the whole life cycle, and calls out of order */
    F0 e_init = FN(F0, "I88KChlynSs#libSceErrorDialog"), e_status = FN(F0, "WWiGuh9XfgQ#libSceErrorDialog"),
       e_close = FN(F0, "ekXHb1kDBl0#libSceErrorDialog"), e_term = FN(F0, "9XAxK2PMwk8#libSceErrorDialog");
    F1 e_open = FN(F1, "M2ZF-ClLhgY#libSceErrorDialog");
    struct { uint64_t size; int32_t code, user; } ep = {16, (int32_t)0x80020002, 1};
    CHECK_EQ(e_status(), 0); CHECK_EQ(e_term(), CD(3)); CHECK_EQ(e_open(&ep), CD(6)); CHECK_EQ(e_close(), CD(0xB));
    CHECK_EQ(e_init(), 0); CHECK_EQ(e_init(), CD(4)); CHECK_EQ(e_status(), 1); CHECK_EQ(e_open(NULL), CD(0xD));
    CHECK_EQ(e_open(&ep), 0); CHECK_EQ(e_status(), 3); CHECK_EQ(e_open(&ep), 0);
    CHECK_EQ(e_term(), 0); CHECK_EQ(e_status(), 0);

    /* InvitationDialog: closes by itself as "cancelled" and gives the game its argument back */
    F0 i_init = FN(F0, "XvA5KS56wcs#libSceInvitationDialog"), i_status = FN(F0, "9+g9iOq+7kg#libSceInvitationDialog"),
       i_term = FN(F0, "B6HVJtDYxEE#libSceInvitationDialog");
    F1 i_open = FN(F1, "0zU0G+wiVLA#libSceInvitationDialog"), i_result = FN(F1, "8XKR6wa64iQ#libSceInvitationDialog");
    struct { uint8_t base[48]; uint32_t size; int32_t mode, user; void *arg, *data; uint8_t pad[64]; } ip;
    struct { void *arg; int32_t error; uint32_t result; void *users; uint8_t pad[32]; } ir = {0};
    memset(&ip, 0, sizeof ip); ip.mode = 1; ip.arg = &ep;
    CHECK_EQ(i_result(&ir), CD(3)); CHECK_EQ(i_open(&ip), CD(6));
    CHECK_EQ(i_init(), 0); CHECK_EQ(i_result(&ir), CD(5)); CHECK_EQ(i_open(NULL), CD(0xD));
    ip.mode = 7; CHECK_EQ(i_open(&ip), CD(0xA)); ip.mode = 2; CHECK_EQ(i_open(&ip), 0); CHECK_EQ(i_status(), 3);
    memset(&ir, 0xAA, sizeof ir); CHECK_EQ(i_result(NULL), CD(0xD)); CHECK_EQ(i_result(&ir), 0);
    CHECK(ir.arg == &ep); CHECK_EQ(ir.error, 0); CHECK_EQ(ir.result, 1); CHECK(ir.users == NULL); CHECK_EQ(ir.pad[31], 0);
    CHECK_EQ(i_term(), 0); CHECK_EQ(i_term(), CD(3));

    /* Commerce: the status belongs to the core, which owns Initialize/Open */
    F0 c_status = FN(F0, "CCbC+lqqvF0#libSceNpCommerce"), c_close = FN(F0, "NU3ckGHMFXo#libSceNpCommerce");
    F1 c_result = FN(F1, "r42bWcQbtZY#libSceNpCommerce");
    struct { int32_t result; uint8_t authorized, pad[3]; void *user; uint8_t rest[32]; } cr = {0};
    CHECK_EQ(c_status(), 0); CHECK_EQ(c_close(), CD(3)); CHECK_EQ(c_result(&cr), CD(5));
    victory_set_commerce_status(running); CHECK_EQ(c_status(), 2); CHECK_EQ(c_result(&cr), CD(5));
    victory_set_commerce_status(finished); memset(&cr, 0xAA, sizeof cr);
    CHECK_EQ(c_result(NULL), CD(0xD)); CHECK_EQ(c_result(&cr), 0); CHECK_EQ(cr.result, 1); CHECK_EQ(cr.authorized, 0);
    CHECK(cr.user == NULL); CHECK_EQ(c_close(), CD(0xC));

    /* SharePlay: nobody connected; exactly 0x38 bytes are written */
    uint8_t sp[0x40]; memset(sp, 0xAA, sizeof sp); F1 sp_info = FN(F1, "OOrLKB0bSDs#libSceSharePlay");
    CHECK_EQ(sp_info(NULL), (int32_t)0x810E0001); CHECK_EQ(sp_info(sp), 0); CHECK_EQ(sp[0], 0); CHECK_EQ(sp[0x37], 0);
    CHECK_EQ(sp[0x38], 0xAA);

    /* Online: a request is accepted and completes as "signed out" */
    FIP t_ctx = FN(FIP, "BIkMmUfNKWM#libSceNpTus"), t_poll = FN(FIP, "t7b6dmpQNiI#libSceNpTus"),
        s_poll = FN(FIP, "m1DfNRstkSQ#libSceNpScore");
    FI t_req = FN(FI, "3bh2aBvvmvM#libSceNpTus"), t_delreq = FN(FI, "CcIH40dYS88#libSceNpTus"),
       t_delctx = FN(FI, "H3uq7x0sZOI#libSceNpTus");
    char np_id[36] = "player"; int32_t result = 0;
    CHECK_EQ(t_ctx(0, NULL), (int32_t)0x8055070C); int32_t ctx = t_ctx(0, np_id); CHECK(ctx > 0);
    CHECK_EQ(t_req(0), (int32_t)0x8055070E); int32_t req = t_req(ctx); CHECK(req > 0); CHECK(t_req(ctx) != req);
    CHECK_EQ(FN(FI, "uHtKS5V1T5k#libSceNpTus")(req), 0);
    CHECK_EQ(t_poll(req, &result), 0); CHECK_EQ(result, SIGNED_OUT); CHECK_EQ(t_poll(req, NULL), (int32_t)0x8055070C);
    CHECK_EQ(t_poll(-1, &result), (int32_t)0x8055070E); CHECK_EQ(t_delreq(req), 0); CHECK_EQ(t_delctx(ctx), 0);
    CHECK_EQ(FN(FI, "0DT5bP6YzBo#libSceNpTus")(req), SIGNED_OUT);
    CHECK_EQ(FN(FI, "ANJssPz3mY0#libSceNpScore")(5), 0); result = 0; CHECK_EQ(s_poll(5, &result), 0); CHECK_EQ(result, SIGNED_OUT);
    CHECK(FN(F0, "GpLQDNKICac#libSceNpManager")() > 0);
    FPP country = FN(FPP, "Ghz9iWDUtC4#libSceNpManager"); FIPP lang = FN(FIPP, "KZ1Mj9yEGYc#libSceNpManager");
    CHECK_EQ(country(np_id, NULL), (int32_t)0x80550003); CHECK_EQ(country(np_id, sp), SIGNED_OUT);
    CHECK_EQ(lang(1, NULL, sp), (int32_t)0x80550003); CHECK_EQ(lang(1, np_id, sp), SIGNED_OUT);
    CHECK_EQ(FN(FI, "AN3h0EBSX7A#libSceNpSignaling")(1), SIGNED_OUT);
    CHECK_EQ(FN(F0, "2qSZ0DgwTsc#libSceNpWebApi")(), SIGNED_OUT);

    /* Calls that only need to succeed */
    static const char *const ok[] = {"gky0+oaNM4k#libSceNetCtl", "Z4wwCFiBELQ#libSceNetCtl", "pFzhpCMlJXQ#libSceNpMatching2",
        "tIYf0W5VTi8#libSceScreenShot", "2xxUtuC-RzE#libSceScreenShot", "ahHhOf+QNkQ#libSceScreenShot",
        "isruqthpYcw#libSceSharePlay", "co2NCj--pnc#libSceSharePlay", "UaLjloJinow#libSceSharePlay",
        "9kPCz7Or+1Y#libSceSystemService"};
    for (size_t i = 0; i < sizeof ok / sizeof *ok; ++i) CHECK_EQ(FN(F0, ok[i])(), 0);
    puts("offline: ok"); return 0;
}
