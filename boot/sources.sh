# SPDX-License-Identifier: GPL-2.0-or-later
# What goes around a translated program, for the scripts that build one: boot/build.sh, tests/boot/build.sh, switch/build.sh.
core=external/ps4_core/port
core_sources=() # the parts of PS4 Core that do not need a video card, SDL or ffmpeg, as they are
for part in runtime runtime_{content,file,kernel,mutex,rtc,rwlock,savedata,sema,services,time}; do core_sources+=("$core/src/$part.c"); done
boot_sources=(boot/boot.c boot/guest_thread.c boot/guest_memory.c boot/files.c boot/{events,video,gpu,ahead,census,gnm,pad,audio,movie}.c boot/mix.c boot/unfinished.c src/event_flag.c src/offline_services.c src/victory_imports.c)
core_flags=(-include boot/core.h -I"$core/src" -I"$core" -Wno-unused-parameter -Wno-unused-function)
boot_flags=(-Irecomp/runtime -I"$core/src" -I"$core")
# For the Switch, after the ones of switch/flags.sh. The core's warnings are about another system.
switch_sources=(boot/sync.c boot/switch/core_switch.c boot/switch/host.c boot/switch/profile.c boot/switch/speed.c)
switch_flags=(-Dsigjmp_buf=jmp_buf -Wno-attributes)
switch_core_flags=("${core_flags[@]}" "${switch_flags[@]}" -Iboot/switch -w -Werror=implicit-function-declaration -Werror=int-conversion)
