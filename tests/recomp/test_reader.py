#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""recomp.py with a file that says it is of the PS4: refused, unless it is only to check. test_reader.py PROGRAMS.so"""
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

RECOMP = Path(__file__).resolve().parents[2] / "recomp/recomp.py"


def run(*arguments):
    done = subprocess.run([sys.executable, RECOMP, *arguments], capture_output=True, encoding="utf-8")
    return done.returncode, done.stdout + done.stderr


data = bytearray(Path(sys.argv[1]).read_bytes())
headers, = struct.unpack_from("<Q", data, 0x20)
count, = struct.unpack_from("<H", data, 0x38)
stack = next(headers + i * 56 for i in range(count) if struct.unpack_from("<I", data, headers + i * 56)[0] == 0x6474e551)
struct.pack_into("<I", data, stack, 0x61000000)  # the segment with the PS4's own tables; here, an empty one
with tempfile.TemporaryDirectory() as folder:
    file, output = Path(folder) / "ps4.elf", Path(folder) / "c"
    file.write_bytes(data)
    code, text = run(file, output)
    assert code and "formato do PS4" in text and "Traceback" not in text and not output.exists(), text
    code, text = run(file, "--check")
    assert code == 0 and " 0 sem tradução" in text and "com tabela: 2" in text, text
    code, text = run(file)
    assert code == 2, text
print("leitor: ok")
