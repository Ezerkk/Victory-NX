/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Dialogs, capture, Share Play and online services, answered as a console with no network and a user
 * signed out of PSN. Dialogs finish at once; online requests are accepted and complete with
 * "signed out", the same answer PS4 Core gives for the rest of these libraries.
 *
 * Error codes, structure layouts and call order checks follow shadPS4 at commit 620a7e1
 * (https://github.com/shadps4-emu/shadPS4, GPL-2.0-or-later, shadPS4 Emulator Project).
 */
#include "victory_imports.h"
#include <stdatomic.h>
#include <string.h>

#define ERR(n) ((int32_t)UINT32_C(n))
#define NP_INVALID_ARGUMENT ERR(0x80550003)
#define NP_SIGNED_OUT ERR(0x80550006)
#define COMMUNITY_INSUFFICIENT_ARGUMENT ERR(0x8055070C)
#define COMMUNITY_INVALID_ID ERR(0x8055070E)
#define SHARE_PLAY_INVALID_ARGS ERR(0x810E0001)
#define DIALOG_NOT_INITIALIZED ERR(0x80B80003)
#define DIALOG_ALREADY_INITIALIZED ERR(0x80B80004)
#define DIALOG_NOT_FINISHED ERR(0x80B80005)
#define DIALOG_INVALID_STATE ERR(0x80B80006)
#define DIALOG_PARAM_INVALID ERR(0x80B8000A)
#define DIALOG_NOT_RUNNING ERR(0x80B8000B)
#define DIALOG_ALREADY_CLOSE ERR(0x80B8000C)
#define DIALOG_ARG_NULL ERR(0x80B8000D)
enum { ST_NONE, ST_INITIALIZED, ST_RUNNING, ST_FINISHED };
enum { RESULT_USER_CANCELED = 1 };

static int32_t VICTORY_ABI ok(void) { return 0; }
static int32_t VICTORY_ABI signed_out(void) { return NP_SIGNED_OUT; }

static int32_t dialog_init(int *st) {
    if (*st != ST_NONE) return DIALOG_ALREADY_INITIALIZED;
    *st = ST_INITIALIZED;
    return 0;
}
static int32_t dialog_term(int *st) {
    if (*st == ST_NONE) return DIALOG_NOT_INITIALIZED;
    *st = ST_NONE;
    return 0;
}

/* ErrorDialog */
static int error_status;
static int32_t VICTORY_ABI error_init(void) { return dialog_init(&error_status); }
static int32_t VICTORY_ABI error_term(void) { return dialog_term(&error_status); }
static int32_t VICTORY_ABI error_update(void) { return error_status; }
static int32_t VICTORY_ABI error_close(void) { return DIALOG_NOT_RUNNING; } /* it never stays open */
static int32_t VICTORY_ABI error_open(const void *param) {
    if (error_status == ST_NONE) return DIALOG_INVALID_STATE;
    if (!param) return DIALOG_ARG_NULL;
    error_status = ST_FINISHED;
    return 0;
}

/* InvitationDialog */
typedef struct { uint8_t base[48]; uint32_t size; int32_t mode, user; void *callback_arg, *data; } InvitationParam;
typedef struct { void *callback_arg; int32_t error; uint32_t result; void *sent_to; uint8_t reserved[32]; } InvitationResult;
static int invitation_status;
static void *invitation_arg;
static int32_t VICTORY_ABI invitation_init(void) { return dialog_init(&invitation_status); }
static int32_t VICTORY_ABI invitation_term(void) { return dialog_term(&invitation_status); }
static int32_t VICTORY_ABI invitation_update(void) { return invitation_status; }
static int32_t VICTORY_ABI invitation_open(const InvitationParam *param) {
    if (invitation_status == ST_NONE) return DIALOG_INVALID_STATE;
    if (!param) return DIALOG_ARG_NULL;
    if (param->mode != 1 && param->mode != 2) return DIALOG_PARAM_INVALID; /* send, receive */
    invitation_arg = param->callback_arg;
    invitation_status = ST_FINISHED;
    return 0;
}
static int32_t VICTORY_ABI invitation_result(InvitationResult *out) {
    if (invitation_status == ST_NONE) return DIALOG_NOT_INITIALIZED;
    if (invitation_status != ST_FINISHED) return DIALOG_NOT_FINISHED;
    if (!out) return DIALOG_ARG_NULL;
    memset(out, 0, sizeof *out);
    out->callback_arg = invitation_arg;
    out->result = RESULT_USER_CANCELED;
    return 0;
}

/* NpCommerceDialog: Initialize, Open and UpdateStatus are the core's */
typedef struct { int32_t result; uint8_t authorized, pad[3]; void *user_data; uint8_t reserved[32]; } CommerceResult;
static int32_t(VICTORY_ABI *commerce_core_status)(void);
void victory_set_commerce_status(int32_t(VICTORY_ABI *status)(void)) { commerce_core_status = status; }
static int32_t VICTORY_ABI commerce_status(void) { return commerce_core_status ? commerce_core_status() : ST_NONE; }
static int32_t VICTORY_ABI commerce_close(void) {
    switch (commerce_status()) {
    case ST_NONE: return DIALOG_NOT_INITIALIZED;
    case ST_INITIALIZED: return DIALOG_NOT_RUNNING;
    case ST_FINISHED: return DIALOG_ALREADY_CLOSE;
    default: return 0;
    }
}
static int32_t VICTORY_ABI commerce_result(CommerceResult *out) {
    if (!out) return DIALOG_ARG_NULL;
    if (commerce_status() != ST_FINISHED) return DIALOG_NOT_FINISHED;
    memset(out, 0, sizeof *out);
    out->result = RESULT_USER_CANCELED;
    return 0;
}

/* SharePlay: no connection (status 0, dormant) */
static int32_t VICTORY_ABI share_play_info(void *info) {
    if (!info) return SHARE_PLAY_INVALID_ARGS;
    memset(info, 0, 0x38);
    return 0;
}

/* NpManager */
static atomic_int next_id = 1;
static int32_t new_id(void) { return atomic_fetch_add(&next_id, 1); }
static int32_t VICTORY_ABI np_create_request(void) { return new_id(); }
static int32_t VICTORY_ABI np_country(const void *online_id, void *country) {
    return online_id && country ? NP_SIGNED_OUT : NP_INVALID_ARGUMENT;
}
static int32_t VICTORY_ABI np_language(int32_t request, const void *online_id, void *language) {
    (void)request;
    return online_id && language ? NP_SIGNED_OUT : NP_INVALID_ARGUMENT;
}

/* NpScore and NpTus: Async calls queue a request, PollAsync reports how it ended */
static int32_t VICTORY_ABI community_async(int32_t request) { return request > 0 ? 0 : COMMUNITY_INVALID_ID; }
static int32_t VICTORY_ABI community_poll(int32_t request, int32_t *result) {
    if (request <= 0) return COMMUNITY_INVALID_ID;
    if (!result) return COMMUNITY_INSUFFICIENT_ARGUMENT;
    *result = NP_SIGNED_OUT;
    return 0;
}
static int32_t VICTORY_ABI tus_create_ctx(uint32_t label, const void *np_id) {
    (void)label;
    return np_id ? new_id() : COMMUNITY_INSUFFICIENT_ARGUMENT;
}
static int32_t VICTORY_ABI tus_create_request(int32_t ctx) { return ctx > 0 ? new_id() : COMMUNITY_INVALID_ID; }

#define I VICTORY_IMPORT
const VictoryImport victory_offline_imports[] = {
    I("ekXHb1kDBl0#libSceErrorDialog", "sceErrorDialogClose", error_close),
    I("I88KChlynSs#libSceErrorDialog", "sceErrorDialogInitialize", error_init),
    I("M2ZF-ClLhgY#libSceErrorDialog", "sceErrorDialogOpen", error_open),
    I("9XAxK2PMwk8#libSceErrorDialog", "sceErrorDialogTerminate", error_term),
    I("WWiGuh9XfgQ#libSceErrorDialog", "sceErrorDialogUpdateStatus", error_update),
    I("8XKR6wa64iQ#libSceInvitationDialog", "sceInvitationDialogGetResult", invitation_result),
    I("XvA5KS56wcs#libSceInvitationDialog", "sceInvitationDialogInitialize", invitation_init),
    I("0zU0G+wiVLA#libSceInvitationDialog", "sceInvitationDialogOpen", invitation_open),
    I("B6HVJtDYxEE#libSceInvitationDialog", "sceInvitationDialogTerminate", invitation_term),
    I("9+g9iOq+7kg#libSceInvitationDialog", "sceInvitationDialogUpdateStatus", invitation_update),
    I("tIYf0W5VTi8#libSceScreenShot", "sceScreenShotDisable", ok),
    I("2xxUtuC-RzE#libSceScreenShot", "sceScreenShotEnable", ok),
    I("ahHhOf+QNkQ#libSceScreenShot", "sceScreenShotSetOverlayImage", ok),
    I("OOrLKB0bSDs#libSceSharePlay", "sceSharePlayGetCurrentConnectionInfo", share_play_info),
    I("isruqthpYcw#libSceSharePlay", "sceSharePlayInitialize", ok),
    I("co2NCj--pnc#libSceSharePlay", "sceSharePlaySetProhibition", ok),
    I("UaLjloJinow#libSceSharePlay", "sceSharePlayTerminate", ok),
    I("9kPCz7Or+1Y#libSceSystemService", "sceSystemServiceReenableMusicPlayer", ok),
    I("gky0+oaNM4k#libSceNetCtl", "sceNetCtlInit", ok),
    I("Z4wwCFiBELQ#libSceNetCtl", "sceNetCtlTerm", ok),
    I("NU3ckGHMFXo#libSceNpCommerce", "sceNpCommerceDialogClose", commerce_close),
    I("r42bWcQbtZY#libSceNpCommerce", "sceNpCommerceDialogGetResult", commerce_result),
    I("CCbC+lqqvF0#libSceNpCommerce", "sceNpCommerceDialogGetStatus", commerce_status),
    I("GpLQDNKICac#libSceNpManager", "sceNpCreateRequest", np_create_request),
    I("Ghz9iWDUtC4#libSceNpManager", "sceNpGetAccountCountry", np_country),
    I("KZ1Mj9yEGYc#libSceNpManager", "sceNpGetAccountLanguage", np_language),
    I("pFzhpCMlJXQ#libSceNpMatching2", "sceNpMatching2AbortContextStart", ok),
    I("7SuMUlN7Q6I#libSceNpScore", "sceNpScoreGetFriendsRankingAsync", community_async),
    I("Rd27dqUFZV8#libSceNpScore", "sceNpScoreGetRankingByNpIdAsync", community_async),
    I("rShmqXHwoQE#libSceNpScore", "sceNpScoreGetRankingByRangeAsync", community_async),
    I("m1DfNRstkSQ#libSceNpScore", "sceNpScorePollAsync", community_poll),
    I("ANJssPz3mY0#libSceNpScore", "sceNpScoreRecordScoreAsync", community_async),
    I("AN3h0EBSX7A#libSceNpSignaling", "sceNpSignalingGetConnectionInfo", signed_out),
    I("BIkMmUfNKWM#libSceNpTus", "sceNpTusCreateNpTitleCtx", tus_create_ctx),
    I("3bh2aBvvmvM#libSceNpTus", "sceNpTusCreateRequest", tus_create_request),
    I("0DT5bP6YzBo#libSceNpTus", "sceNpTusDeleteMultiSlotData", signed_out),
    I("H3uq7x0sZOI#libSceNpTus", "sceNpTusDeleteNpTitleCtx", community_async),
    I("CcIH40dYS88#libSceNpTus", "sceNpTusDeleteRequest", community_async),
    I("uHtKS5V1T5k#libSceNpTus", "sceNpTusGetDataAsync", community_async),
    I("Qyek420uZmM#libSceNpTus", "sceNpTusGetMultiSlotDataStatusAsync", community_async),
    I("t7b6dmpQNiI#libSceNpTus", "sceNpTusPollAsync", community_poll),
    I("G68xdfQuiyU#libSceNpTus", "sceNpTusSetDataAsync", community_async),
    I("2qSZ0DgwTsc#libSceNpWebApi", "sceNpWebApiGetErrorCode", signed_out),
    {NULL, NULL, NULL},
};
