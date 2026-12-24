/* SPDX-License-Identifier: GPL-2.0-or-later
 * The clearing of a DkCmdBuf, without what deko3d 0.5.0 loses in it. A DkCmdBuf writes the computations, the fences and
 * the list of what it sends in pieces of 1 KiB, chained from the newest. dkCmdBufClear should make all of them free, but
 * writes over the link of the newest one, and the others are never used nor given back: a frame with many computations
 * loses some KiB. The fault was found by Ounce2NX (https://github.com/traumzip/Ounce2NX, MIT), which corrects the library;
 * here the older ones become free before the library is called, and it finds only the newest.
 * switch/check_deko3d.sh stops the build if the library is another, where this may be in another place. */
#ifndef VICTORY_COMMANDS_H
#define VICTORY_COMMANDS_H
#include <stddef.h>

typedef struct CommandPiece { struct CommandPiece *next; size_t size; } CommandPiece;
typedef struct { CommandPiece *used, *free; } CommandPieces;
enum { COMMAND_PIECES_AT = 32 }; /* in what a DkCmdBuf points to */

static inline void command_pieces_free(CommandPieces *pieces) {
    CommandPiece *const older = pieces->used ? pieces->used->next : NULL;
    if (!older) return;
    CommandPiece *last = older;
    while (last->next) last = last->next;
    last->next = pieces->free;
    pieces->free = older;
    pieces->used->next = NULL;
}

#ifdef __SWITCH__
#include <deko3d.h>
static inline void commands_clear(DkCmdBuf commands) {
    command_pieces_free((CommandPieces *)(void *)((char *)commands + COMMAND_PIECES_AT));
    dkCmdBufClear(commands);
}
static inline void commands_destroy(DkCmdBuf commands) { /* which also clears */
    commands_clear(commands);
    dkCmdBufDestroy(commands);
}
#endif
#endif
