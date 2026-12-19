/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * What PS4 Core (https://github.com/HayatoG/ps4_core) expects each port to provide. Its runtime.c
 * calls the resolvers of earlier games by name, so ours answers through the first one and the rest
 * are empty; the core itself stays unmodified.
 */
#include "../src/victory_imports.h"

uintptr_t runtime_services_resolve(const char *name); /* PS4 Core, runtime_services.c */

uintptr_t runtime_tlg_resolve(const char *name) {
    static int ready;
    if (!ready) {
        ready = 1;
        victory_set_commerce_status(
            (int32_t(VICTORY_ABI *)(void))runtime_services_resolve("LR5cwFMMCVE#libSceNpCommerce"));
    }
    return victory_resolve(name);
}

#define NOT_USED(fn) uintptr_t fn(const char *name) { (void)name; return 0; }
NOT_USED(runtime_gr2_resolve)
NOT_USED(runtime_gr2_np_resolve)
NOT_USED(runtime_gr2_font_resolve)
NOT_USED(runtime_gr2_json_resolve)
NOT_USED(runtime_gr2_audio3d_resolve)
NOT_USED(runtime_infamous_resolve)
void runtime_gr2_audio3d_report(void) {}
