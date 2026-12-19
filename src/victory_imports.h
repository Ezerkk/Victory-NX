/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * The system functions J-Stars Victory VS+ imports and PS4 Core does not provide, looked up by
 * "NID#library". Portable C: the PC build and the Switch build use the same files.
 */
#ifndef VICTORY_IMPORTS_H
#define VICTORY_IMPORTS_H
#include <stddef.h>
#include <stdint.h>

/* The game calls with the System V convention. On ARM64 the recompiled code goes through a thunk. */
#if defined(__x86_64__)
#define VICTORY_ABI __attribute__((sysv_abi))
#else
#define VICTORY_ABI
#endif

/* Host function for an import, or 0 when it is not one of ours. */
uintptr_t victory_resolve(const char *nid_lib);
const char *victory_import_name(const char *nid_lib);
size_t victory_import_count(void);

/* The core owns the commerce dialog (Initialize, Open, UpdateStatus); this is where the other three
 * functions read its status from. Without it the dialog counts as not initialized. */
void victory_set_commerce_status(int32_t(VICTORY_ABI *status)(void));

/* Tables of each file, ended by a NULL id. */
typedef struct { const char *id, *name; void (*function)(void); } VictoryImport;
#define VICTORY_IMPORT(id, name, fn) {id, name, (void (*)(void))(fn)}
extern const VictoryImport victory_event_flag_imports[], victory_offline_imports[];

/* Event flags (src/event_flag.c), also called directly by the tests. */
typedef struct VictoryEventFlag VictoryEventFlag;
int32_t VICTORY_ABI ef_create(VictoryEventFlag **out, const char *name, uint32_t attr, uint64_t init, const void *param);
int32_t VICTORY_ABI ef_delete(VictoryEventFlag *flag);
int32_t VICTORY_ABI ef_set(VictoryEventFlag *flag, uint64_t bits);
int32_t VICTORY_ABI ef_wait(VictoryEventFlag *flag, uint64_t pattern, uint32_t mode, uint64_t *result, uint32_t *timeout_us);
#endif
