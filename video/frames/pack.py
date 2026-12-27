#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Makes the file that the frame generator needs, limitlessnx-network.pack, from the Lossless.dll of your own copy of
Lossless Scaling (3.2.2 or 3.3). The conversion is limitlessNX's (external/limitlessnx/tools). Its own command only accepts
what one compiler makes, byte by byte; here the shaders are checked before they are compiled, and the compiler is ours.

pack.py LOSSLESS.DLL UAM OUTPUT        see build.sh. Do not share the output."""
import hashlib
import sys
from pathlib import Path

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "external/limitlessnx/tools"))
from lsfg_convert import abi, convert, known, pack  # noqa: E402


def main(dll, uam, output):
    source, params = convert.shader_set(Path(dll).read_bytes())
    wanted = known.KNOWN.get(source.hex())
    if not wanted:
        raise convert.ConvertError("esta Lossless.dll não é a 3.2.2 nem a 3.3 do Lossless Scaling que o limitlessNX conhece")
    glsl = convert.baked(params())
    wrong = [n for n in wanted["glsl"] if hashlib.sha256(glsl.get(n, "").encode()).hexdigest() != wanted["glsl"][n]]
    if wrong or set(glsl) != set(wanted["glsl"]):
        raise convert.ConvertError(f"a conversão saiu errada em {len(wrong)} shaders; nada foi escrito")
    modules = convert.compile_all(glsl, str(Path(uam).resolve()))
    data = pack.write(modules, abi.abi(), source)
    Path(output).write_bytes(data)
    same = sum(hashlib.sha256(m).hexdigest() == wanted["dksh"].get(n) for n, m in modules.items())
    print(f"quadros: {len(modules)} shaders em {output}, {len(data) >> 10} KiB; {same} iguais aos do compilador do Ounce2NX")


if __name__ == "__main__":
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    try:
        main(*sys.argv[1:])
    except (OSError, convert.ConvertError, pack.PackError) as error:
        sys.exit(f"quadros: {error}")
