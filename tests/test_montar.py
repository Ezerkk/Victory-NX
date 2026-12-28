#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""What montar.py says of the folders that it receives. test_montar.py FOLDER (with the files of tests/recomp/build.sh)"""
import io
import json
import subprocess
import sys
import tempfile
from contextlib import redirect_stdout
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path[:0] = [str(ROOT), str(ROOT / "recomp"), str(ROOT / "tests/recomp")]
import make_ps4  # noqa: E402
import montar  # noqa: E402
import ps4  # noqa: E402

PROGRAM, MODULE = ((Path(sys.argv[1]) / name).read_bytes() for name in ("ps4_program.elf", "ps4_module.elf"))


def check(*folders, yes=True):
    said = io.StringIO()
    with redirect_stdout(said):
        try:
            result = montar.check_game(list(folders), yes)
        except montar.Stop as problem:
            return None, f"{said.getvalue()}\n{problem}"
    return result, said.getvalue()


def write(folder, files):
    for name, data in files.items():
        (folder / name).parent.mkdir(parents=True, exist_ok=True)
        (folder / name).write_bytes(data)


with tempfile.TemporaryDirectory() as folder:
    folder = Path(folder)
    montar.LOG = folder / "log.txt"
    game, update, other = folder / "jogo é", folder / "update", folder / "outra"
    for f in (game, update, other):
        f.mkdir()
    write(other, {"jogo.pkg": b"x"})
    result, text = check(other)
    assert result is None and "Não achei o eboot.bin" in text and ".pkg" in text, text
    write(game, {"CUSA/eboot.bin": make_ps4.pack(PROGRAM, 2), "CUSA/sce_module/libc.prx": make_ps4.pack(MODULE),
                 "CUSA/sce_module/libSceFios2.prx": MODULE})
    result, text = check(game)
    assert result is None and "SELF cifrado" in text and "já decifrado" in text, text
    write(update, {"EBOOT.BIN": make_ps4.pack(PROGRAM)})
    result, text = check(game, update)
    assert result is None and "Faltam arquivos do jogo" in text and "indique também a pasta" in text, text
    names = list(montar.DATA)
    write(game, {f"CUSA/{name}": b"base" for name in names if "patch" not in name})
    result, text = check(game, update)
    assert result is None and "battle" not in text and "patch" in text, text
    write(update, {name: b"update" for name in names if "patch" in name or "game" in name})

    (_, data), text = check(game, update, yes=False)  # with nothing to compare with, it asks nothing
    assert set(data) == set(names) and "Não dá para conferir a versão" in text and "foi testado, " not in text and "Tamanho" not in text, text
    montar.TESTED = folder / "testado.json"
    montar.TESTED.write_text(json.dumps({"programas": {name: ["outro"] for name in montar.PROGRAMS}, "dados": dict.fromkeys(names, 5)}), "utf-8")
    montar.load_tested()

    for pair in ((game, update), (update, game), (folder,)):  # in any order, or both inside another one
        (chosen, data), text = check(*pair)
        assert chosen["eboot"][0] == update / "EBOOT.BIN" and chosen["eboot"][1][:4] == b"\x7fELF" and "NÃO é o que foi testado" in text, text
        assert set(data) == set(names) and all((data[n].read_bytes() == b"update") == ("patch" in n or "game" in n) for n in names), data
        assert "Tamanho diferente" in text and "sem o filme" in text and "conferir a versão" not in text, text
    montar.input = lambda question: "n"
    assert "cancelada" in check(game, update, yes=False)[1]

    # The one that was tested is chosen among others, by what it has and not by how its file is
    mark = ps4.Module("x", PROGRAM).mark
    montar.PROGRAMS["eboot"].add(mark)
    write(game, {"CUSA/eboot.bin": make_ps4.pack(PROGRAM)})
    write(update, {"EBOOT.BIN": PROGRAM[:-1] + bytes([PROGRAM[-1] ^ 1])})
    (chosen, _), text = check(game, update)
    assert chosen["eboot"][0] == game / "CUSA/eboot.bin" and chosen["eboot"][2] == mark and "o mesmo que foi testado" in text, text

    card = folder / "cartão/switch"
    files = {"jogo/" + n: game / "CUSA" / n for n in names if "patch" not in n}
    with redirect_stdout(io.StringIO()):
        montar.copy(files, card)
    before = {n: (card / n).stat().st_mtime_ns for n in files}
    (card / "jogo" / names[0]).write_bytes(b"cortado")
    with redirect_stdout(io.StringIO()) as said:
        montar.copy(files, card)
    assert said.getvalue().count("\n") == 1 and all((card / n).read_bytes() == b"base" for n in files) and not list(card.rglob("*.parcial"))

# What it downloads is what the rest of the project asks for
sources = {folder: commit for folder, (_, _, commit) in montar.SOURCES.items()}
wanted = (ROOT / "shaders/build.sh").read_text("utf-8").split("\nCOMMIT=")[1].split("\n")[0]
assert sources["external/OlympusPort"].startswith(wanted)
link = subprocess.run(["git", "ls-files", "-s", "external/ps4_core"], cwd=ROOT, capture_output=True, text=True).stdout.split()
assert not link or link[1] == sources["external/ps4_core"], link
assert montar.PYTHON_PACKAGES["iced_x86"] == (ROOT / "recomp/requirements.txt").read_text("utf-8").strip()
print("montador: ok")
