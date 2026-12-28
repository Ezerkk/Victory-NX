# SPDX-License-Identifier: GPL-2.0-or-later
# What goes around a translated program, for the scripts that build one: boot/build.sh, tests/boot/build.sh, switch/build.sh.
core=external/ps4_core/port
core_sources=() # the parts of PS4 Core that do not need a video card, SDL or ffmpeg, as they are
for part in runtime runtime_{content,file,kernel,mutex,rtc,rwlock,savedata,sema,services,time}; do core_sources+=("$core/src/$part.c"); done
boot_sources=(boot/boot.c boot/guest_thread.c boot/guest_memory.c boot/files.c boot/{events,video,gpu,ahead,census,gnm,pad,audio,movie,film}.c boot/mix.c boot/unfinished.c src/event_flag.c src/offline_services.c src/victory_imports.c)
core_flags=(-include boot/core.h -I"$core/src" -I"$core" -Wno-unused-parameter -Wno-unused-function)
boot_flags=(-Irecomp/runtime -I"$core/src" -I"$core")
# The films need FFmpeg: the one of devkitPro (switch-ffmpeg) for the Switch and, for the PC, the one of MSYS2, whose libraries
# are found when the program starts: FILMS=1, which the tests use, or they are half a second of a black picture.
films_flags=() films_libraries=()
if [[ -n ${FILMS:-} ]]; then
    ffmpeg=$(dirname -- "$(command -v clang || echo "$PWD/../ferramentas/msys64/clang64/bin/clang")")/..
    films_flags=(-DFILMS) films_libraries=("$ffmpeg"/lib/lib{avformat,avcodec,swresample,avutil}.dll.a)
fi
switch_ffmpeg=${DKP:-/c/devkitPro}/portlibs/switch
switch_films_flags=(-DFILMS -isystem "$(cygpath -m "$switch_ffmpeg" 2>/dev/null || echo "$switch_ffmpeg")/include")
switch_films_libraries=(-L"$(cygpath -m "$switch_ffmpeg" 2>/dev/null || echo "$switch_ffmpeg")/lib" -lavformat -lavcodec -lswresample -lavutil
    -ldav1d -lbz2 -lssh2 -lmbedtls -lmbedx509 -lmbedcrypto -lz)
# For the Switch, after the ones of switch/flags.sh. The core's warnings are about another system.
switch_sources=(boot/sync.c boot/switch/core_switch.c boot/switch/host.c boot/switch/profile.c boot/switch/speed.c boot/switch/fps.c boot/options.c boot/menu.c)
switch_flags=(-Dsigjmp_buf=jmp_buf -Wno-attributes)
switch_core_flags=("${core_flags[@]}" "${switch_flags[@]}" -Iboot/switch -w -Werror=implicit-function-declaration -Werror=int-conversion)
