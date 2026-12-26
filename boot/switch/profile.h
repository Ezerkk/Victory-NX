/* SPDX-License-Identifier: GPL-2.0-or-later
 * Where the processor's time goes while a program runs. */
#ifndef VICTORY_PROFILE_H
#define VICTORY_PROFILE_H
#include "../boot.h"
void profile_thread(uint32_t handle, const char *name, bool helper); /* each thread says it when it starts */
void profile_start(const X64Image *image);
/* What happened since the last time. The places go to `file` when a frame took as long as the ones of a heavy scene */
void profile_report(uint64_t frames, const char *file);
#endif
