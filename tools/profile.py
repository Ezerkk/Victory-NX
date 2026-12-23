#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Gives names to the places that boot/switch/profile.c counted, for this project's own code.

profile.py PERFIL.txt PROGRAM.elf      the .elf of the same build: another one has other addresses

The functions of the translated program stay as numbers. Nothing of its code is read or shown.
"""
import collections
import os
import subprocess
import sys


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    if len(sys.argv) != 3:
        sys.exit("uso: profile.py perfil.txt PROGRAMA.elf")
    with open(sys.argv[1], encoding="utf-8") as file:
        title, *lines = file.read().splitlines()
    print(title)
    all_samples = max(1, int(title.split()[0]))
    places = [line.split() for line in lines]
    own = [(int(at, 16), int(count)) for kind, at, count, _ in places if kind == "nosso"]
    tool = os.environ.get("DEVKITPRO_DIR", "C:/devkitPro") + "/devkitA64/bin/aarch64-none-elf-addr2line"
    names = []
    if own:
        text = "".join(f"{at + 8:#x}\n" for at, _ in own)  # the middle of the 16 bytes
        result = subprocess.run([tool, "-f", "-C", "-s", "-e", sys.argv[2]], input=text, capture_output=True, text=True, check=True)
        out = result.stdout.splitlines()
        names = [f"{out[2 * i][:70]} ({out[2 * i + 1].split(' ')[0]})" for i in range(len(own))]
    functions, exact = collections.Counter(), collections.Counter()
    for (_, count), name in zip(own, names):
        functions[name.split(" (")[0]] += count
        exact[name] += count
    for name, count in exact.most_common(40):
        print(f"linha {100 * count / all_samples:5.2f}%  {name}")
    for name, count in functions.most_common(40):
        print(f"função {100 * count / all_samples:5.2f}%  {name}")
    for kind, at, count, barriers in places:
        if kind == "traduzido" and int(count) * 400 > all_samples:
            print(f"traduzido {100 * int(count) / all_samples:5.2f}%  {at}, em barreiras {100 * int(barriers) // int(count)}%")


main()
