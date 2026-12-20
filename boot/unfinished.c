/* SPDX-License-Identifier: GPL-2.0-or-later
 * The parts of PS4 Core that depend on a video card, SDL or ffmpeg do not exist here yet: their functions are not found,
 * and the program stops with the name of the first one it calls. The rest is of earlier games. */
#include "runtime.h"
#include "gpu/tlggpu.h"

#define NOT_YET(name) uintptr_t name(const char *nid) { (void)nid; return 0; }
NOT_YET(tlggpu_resolve) /* these three: the ones that the game uses are in the other files of this folder */
NOT_YET(runtime_audio_resolve)
NOT_YET(runtime_pad_resolve)
NOT_YET(runtime_videodec_resolve)
NOT_YET(runtime_ajm_resolve)
NOT_YET(runtime_ngs2_resolve)
NOT_YET(runtime_gr2_resolve)
NOT_YET(runtime_gr2_np_resolve)
NOT_YET(runtime_gr2_font_resolve)
NOT_YET(runtime_gr2_json_resolve)
NOT_YET(runtime_gr2_audio3d_resolve)
NOT_YET(runtime_infamous_resolve)
void runtime_gr2_audio3d_report(void) {}
void runtime_audio_report(void) {}
void runtime_pad_report(void) {}
void runtime_ajm_report(void) {}

void tlggpu_note_open(const char *path) { (void)path; }
int tlggpu_cpu_write(void *to, const void *from, int fill, uint64_t size) { (void)to; (void)from; (void)fill; (void)size; return 0; }
/* Dialogs: as without a window, when the core answers by itself */
int tlggpu_text_input_begin(const char *initial, const char *prompt) { (void)initial; (void)prompt; return 0; }
int tlggpu_text_input_poll(char *out, uint64_t size) { (void)out; (void)size; return 0; }
int tlggpu_save_list_begin(int kind, const TlgSaveEntry *entries, int count, int focus) {
    (void)kind; (void)entries; (void)count; (void)focus;
    return 0;
}
int tlggpu_save_list_poll(void) { return -2; }
int tlggpu_save_message_begin(int kind, int code, uint64_t value, const char *text, int buttons, const TlgSaveEntry *entry) {
    (void)kind; (void)code; (void)value; (void)text; (void)buttons; (void)entry;
    return 0;
}
int tlggpu_save_message_poll(void) { return -2; }
void tlggpu_save_dialog_close(void) {}
void tlggpu_save_progress(int kind, int active, int percent, const char *text) { (void)kind; (void)active; (void)percent; (void)text; }
void tlggpu_save_toast(int kind) { (void)kind; }
