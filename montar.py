#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Monta o Victory-Nx com os arquivos do seu próprio jogo.

    montar.py PASTA_DO_JOGO [PASTA_DO_UPDATE]

A pasta é a do jogo já decifrado, com eboot.bin, sce_module e data. O update 1.02 pode estar junto ou em outra pasta.
Nenhum arquivo do jogo é mudado. O resultado, em out/cartao, tem partes do jogo dentro: é só seu, não publique.
"""
import argparse
import hashlib
import importlib.util
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent
WINDOWS = os.name == "nt"
OUT, LOG, LIBRARIES = ROOT / "out/montagem", ROOT / "out/montagem.txt", ROOT / "external/python"
PYTHON_PACKAGES = {"iced_x86": "iced-x86==1.22.0", "mako": "mako==1.4.3"}
SOURCES = {  # folder: (what must be there, where it comes from, commit)
    "external/ps4_core": ("port/src", "https://github.com/HayatoG/ps4_core.git", "404c589883cf1601bbeec5f424218d085d04aa16"),
    "external/OlympusPort": ("gpu", "https://github.com/KaueSantosOFC/OlympusPort", "738638bbb4800870b327b502e0bf681ce2a04ea0ed3e356c75b6ddbd89f18c43"),
}
# {what must be there: devkitPro's package that has it}
FILES = {"devkitA64/bin/aarch64-none-elf-gcc": "switch-dev", "tools/bin/nacptool": "switch-dev", "tools/bin/elf2nro": "switch-dev",
         "libnx/lib/libdeko3d.a": "switch-dev", "portlibs/switch/lib/libavcodec.a": "switch-ffmpeg"}
COMMANDS = {"flex": "flex", "bison": "bison", "patch": "patch", "gcc": "gcc", "g++": "gcc", "git": "git", "awk": "gawk"}
# {program: what its content may be, as Module.mark or the SHA-256 of the whole file} and {file: its size}, of what this was tested with.
# They come from TESTED, which is not in the repository. Without it, what is here cannot be compared.
TESTED = ROOT / "out/do-jogo/testado.json"
PROGRAMS = {"eboot": set(), "libc": set(), "libSceFios2": set()}
DATA = {f"data/PS4/partition_op_{name}_ps4.cpk": None for name in ("battle", "character", "game", "map", "patch", "progress", "sound")}
MOVIES = ("data/PS4/movie/mainmode.mp4", "data/PS4/movie/US/opening_movie_US.mp4", "data/PS4/movie/US/staffroll_US.mp4")


class Stop(Exception):
    """What went wrong and what to do, for who is building."""


def load_tested():
    if TESTED.is_file():
        tested = json.loads(TESTED.read_text("utf-8"))
        for name, marks in tested["programas"].items():
            PROGRAMS[name].update(marks)
        DATA.update(tested["dados"])


def say(text=""):
    print(text, flush=True)
    with LOG.open("a", encoding="utf-8") as log:
        log.write(text + "\n")


def ask(question, yes):
    if yes:
        say(f"{question} sim (--sim)")
        return True
    try:
        return input(f"{question} [s/n] ").strip().lower() in ("s", "sim")
    except EOFError:
        return False


def devkitpro():
    places = [os.environ.get("DEVKITPRO_DIR"), os.environ.get("DEVKITPRO"), "C:/devkitPro" if WINDOWS else "/opt/devkitpro"]
    return next((Path(p) for p in places if p and (Path(p) / "libnx").is_dir()), None)


class Tools:
    def __init__(self, dkp):
        self.dkp = dkp
        inside = dkp / "msys2/usr/bin"
        self.bash = str(inside / "bash.exe") if WINDOWS else "bash"
        self.environment = dict(os.environ, DEVKITPRO_DIR=dkp.as_posix(), PYTHON=Path(sys.executable).as_posix(), PC_CC="gcc",
                                PYTHONPATH=os.pathsep.join(filter(None, (str(LIBRARIES), os.environ.get("PYTHONPATH")))),
                                PYTHONIOENCODING="utf-8", SWITCH_ONLY="1", OPENING="1")
        if WINDOWS:
            self.environment.update(PATH=f"{inside}{os.pathsep}{os.environ['PATH']}", DEVKITPRO_DIR="/" + dkp.as_posix().replace(":", "", 1))
        for name in ("CC", "LDAR", "UNORDERED", "NOT_SOON", "BASH_ENV", "OLYMPUSPORT_DIR"):
            self.environment.pop(name, None)

    def run(self, *command):
        """With what it says on the screen and in the log."""
        with subprocess.Popen(command, cwd=ROOT, env=self.environment, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT, encoding="utf-8", errors="replace") as process:
            for line in process.stdout:
                say("  " + line.rstrip())
        return process.returncode

    def has(self, command):
        return not subprocess.run([self.bash, "-c", f"{command} --version"], env=self.environment, capture_output=True).returncode


def missing_tools(tools):
    """What to get: {"sistema": packages, "python": packages, "fontes": folders}, without the ones that lack nothing."""
    found = {}
    system = {package for file, package in FILES.items() if not any((tools.dkp / (file + end)).is_file() for end in ("", ".exe"))}
    system |= {package for command, package in COMMANDS.items() if not tools.has(command)}
    if system:
        found["sistema"] = sorted(system)
    sys.path.insert(0, str(LIBRARIES))
    importlib.invalidate_caches()
    python = [package for module, package in PYTHON_PACKAGES.items() if importlib.util.find_spec(module) is None]
    if python:
        found["python"] = python
    sources = [folder for folder, (inside, _, _) in SOURCES.items() if not (ROOT / folder / inside).is_dir()]
    if sources:
        found["fontes"] = sources
    return found


def get_tools(tools, missing):
    if "sistema" in missing:
        if not WINDOWS:
            raise Stop(f"Instale o que falta: {', '.join(missing['sistema'])}. Os que começam com switch vêm do dkp-pacman.")
        if tools.run(tools.bash, "-lc", f"pacman -Sy --needed --noconfirm {' '.join(missing['sistema'])}"):
            raise Stop("O pacman do devkitPro não conseguiu instalar os pacotes. A mensagem dele está acima.")
    if "python" in missing:
        if tools.run(sys.executable, "-m", "pip", "install", "--disable-pip-version-check", "--upgrade", "--target", str(LIBRARIES), *missing["python"]):
            raise Stop("O pip não conseguiu baixar as bibliotecas do Python. A mensagem dele está acima.")
    for folder in missing.get("fontes", ()):
        _, url, commit = SOURCES[folder]
        place = (ROOT / folder).as_posix()
        for command in (["init", "-q", f"--object-format={'sha1' if len(commit) == 40 else 'sha256'}", place], ["-C", place, "fetch", "-q", "--depth", "1", url, commit],
                        ["-C", place, "-c", "core.autocrlf=false", "-c", "advice.detachedHead=false", "checkout", "-q", "-f", "FETCH_HEAD"]):
            if tools.run(tools.bash, "-c", 'exec git "$@"', "git", *command):
                raise Stop(f"Não consegui baixar {url}. Confira a internet e rode de novo.")


def check_tools(yes):
    if sys.version_info < (3, 12):
        raise Stop(f"É preciso Python 3.12 ou mais novo; este é o {sys.version.split()[0]}. Baixe em https://www.python.org/downloads/")
    dkp = devkitpro()
    if dkp is None:
        raise Stop("Não achei o devkitPro. Instale por https://devkitpro.org/wiki/Getting_Started, marcando Switch Development.\n"
                   "Se ele estiver em outra pasta que não C:\\devkitPro, diga qual na variável DEVKITPRO_DIR.")
    tools = Tools(dkp)
    if WINDOWS and not Path(tools.bash).is_file():
        raise Stop(f"O devkitPro em {dkp} está sem a pasta msys2. Instale de novo pelo instalador dele.")
    missing = missing_tools(tools)
    if missing:
        names = {"sistema": "pacotes do devkitPro", "python": "bibliotecas do Python, só nesta pasta",
                 "fontes": "código aberto de outros projetos, só nesta pasta"}
        say("Falta baixar:")
        for kind, what in missing.items():
            say(f"  - {names[kind]}: {', '.join(what)}")
        if not ask("Baixar e instalar agora?", yes):
            raise Stop("Sem isso não dá para montar.")
        get_tools(tools, missing)
        missing = missing_tools(tools)
        if missing:
            raise Stop("Ainda falta: " + ", ".join(sum(missing.values(), [])))
    if tools.run(tools.bash, "switch/check_deko3d.sh", tools.environment["DEVKITPRO_DIR"] + "/libnx/lib/libdeko3d.a"):
        raise Stop("A versão do deko3d instalada não é a que o Victory-Nx conhece (0.5.0).")
    say(f"Ferramentas: ok ({dkp})")
    return tools


def find_files(folders):
    """({program: its files}, the folders that have a data/PS4)"""
    programs, roots, packages = {name: [] for name in PROGRAMS}, [], 0
    names = {f"{name.lower()}{end}": name for name in PROGRAMS for end in ((".bin", ".elf") if name == "eboot" else (".prx", ".elf"))}
    for folder in folders:
        for place, inside, files in os.walk(folder):
            place = Path(place)
            if len(place.relative_to(folder).parts) >= 5:
                inside.clear()
            inside.sort()
            if (place / "data/PS4").is_dir():
                roots.append(place)
                inside[:] = [d for d in inside if d.lower() != "data"]
            for file in sorted(files):
                packages += file.lower().endswith(".pkg")
                if file.lower() in names:
                    programs[names[file.lower()]].append(place / file)
    return programs, roots, packages


def check_game(folders, yes):
    """({program: (its file, ELF)}, {place in the card: file})"""
    import ps4
    programs, roots, packages = find_files(folders)
    chosen, tested = {}, {}
    for name, files in programs.items():
        problems = []
        for file in files:
            data = file.read_bytes()
            try:
                elf = ps4.plain(data)
                mark = ps4.Module(file.name, elf).mark
            except (ValueError, ps4.struct.error) as problem:
                problems.append(f"  {file}: {problem}")
                continue
            known = bool({mark, hashlib.sha256(data).hexdigest()} & PROGRAMS[name])
            if name not in chosen or known and not tested[name]:
                chosen[name], tested[name] = (file, elf, mark), known
        if name not in chosen:
            what = "eboot.bin" if name == "eboot" else f"sce_module/{name}.prx"
            if problems:
                raise Stop(f"Nenhum {what} que dê para ler:\n" + "\n".join(problems) +
                           "\nÉ preciso o dump já decifrado, feito no seu próprio PS4 desbloqueado.")
            more = "\nHá arquivos .pkg aí, mas eles não são lidos: é preciso a pasta do jogo já extraída." if packages else ""
            raise Stop(f"Não achei o {what} em: {', '.join(map(str, folders))}{more}")
    say("Programa do jogo:")
    for name, (file, _, mark) in chosen.items():
        what = "o mesmo que foi testado, " if tested[name] else "NÃO é o que foi testado, " if PROGRAMS[name] else ""
        say(f"  {name}: {file}\n    {what}conteúdo {mark}")
    if not all(PROGRAMS.values()):
        say("  Não dá para conferir a versão daqui. Só o jogo CUSA01593 com o update 1.02 foi testado: veja se é o seu.")

    # The update goes over the game: the folder of the chosen program is the last one
    roots.sort(key=lambda root: root == chosen["eboot"][0].parent)
    data = {}
    for root in roots:
        for file in sorted(p for p in (root / "data").rglob("*") if p.is_file()):
            data[file.relative_to(root).as_posix()] = file
    lower = {name.lower(): file for name, file in data.items()}
    lost = [name for name in DATA if name.lower() not in lower]
    if lost:
        raise Stop("Faltam arquivos do jogo:\n" + "\n".join(f"  {name}" for name in lost) +
                   ("\nO partition_op_patch_ps4.cpk é do update 1.02: indique também a pasta dele." if any("patch" in n for n in lost) else ""))
    odd = [f"  {name}: {lower[name.lower()].stat().st_size} bytes, e não {size}" for name, size in DATA.items()
           if size not in (None, lower[name.lower()].stat().st_size)]
    if odd:
        say("Tamanho diferente do que foi testado (cópia incompleta, outra versão ou arquivo mudado):\n" + "\n".join(odd))
    for name in MOVIES:
        if name.lower() not in lower:
            say(f"Aviso: sem o filme {name}")
    say(f"Dados do jogo: {len(data)} arquivos, {sum(f.stat().st_size for f in data.values()) / 1e9:.1f} GB")
    if (odd or any(PROGRAMS[name] and not tested[name] for name in tested)) and not ask("Só o jogo CUSA01593 com o update 1.02 foi testado. Continuar mesmo assim?", yes):
        raise Stop("Montagem cancelada.")
    return chosen, data


def translate(chosen):
    """To C, in OUT. Not again when nothing of it changed."""
    import ps4
    import recomp
    mark = hashlib.sha256()
    for file in sorted((ROOT / "recomp").glob("*.py")):
        mark.update(file.read_bytes().replace(b"\r", b""))
    for name in PROGRAMS:
        mark.update(chosen[name][2].encode())
    done = OUT / "feito.txt"
    if done.is_file() and done.read_text("utf-8") == mark.hexdigest():
        say("Tradução: já estava pronta")
        return
    done.unlink(missing_ok=True)
    say("Traduzindo o programa do jogo para C. Leva alguns minutos, sem mostrar nada...")
    # The names stay in the program, so not the places where the files are
    image = recomp.Image.from_ps4([(f"{name}.elf", chosen[name][1]) for name in PROGRAMS])
    program = recomp.write(OUT, image, 300, "jogo")
    missing = program.translator.missing
    say(f"Tradução: {len(program.functions)} funções, {sum(map(len, program.functions.values()))} instruções, {sum(missing.values())} sem tradução" +
        (f" ({', '.join(f'{name}: {count}' for name, count in sorted(missing.items()))})" if missing else ""))
    done.write_text(mark.hexdigest(), "utf-8")


def copy(files, card):
    """Only what is not there yet."""
    wanted = {}
    for name, file in files.items():
        target, info = card / name, file.stat()
        if not target.is_file() or target.stat().st_size != info.st_size or abs(target.stat().st_mtime - info.st_mtime) > 2:
            wanted[target] = file
    size, there = sum(f.stat().st_size for f in wanted.values()), card
    while not there.exists():
        there = there.parent
    if size + (64 << 20) > shutil.disk_usage(there).free:
        raise Stop(f"Falta espaço em {there}: são precisos {size / 1e9:.1f} GB.")
    for target, file in wanted.items():
        say(f"  {target.relative_to(card)}")
        target.parent.mkdir(parents=True, exist_ok=True)
        partial = target.with_name(target.name + ".parcial")
        shutil.copyfile(file, partial)
        shutil.copystat(file, partial)
        os.replace(partial, target)


def main():
    parser = argparse.ArgumentParser(description="Monta o Victory-Nx com os arquivos do seu próprio jogo.", epilog="Veja docs/INSTALAR.md.")
    parser.add_argument("pastas", type=Path, nargs="*", help="a pasta do jogo e, se estiver separada, a do update 1.02")
    parser.add_argument("--cartao", type=Path, default=ROOT / "out/cartao", help="onde pôr o resultado: pode ser o próprio cartão SD, como F:/")
    parser.add_argument("--lossless", type=Path, metavar="LOSSLESS.DLL", help="a da sua cópia do Lossless Scaling, para os quadros gerados")
    parser.add_argument("--conferir", action="store_true", help="só confere as ferramentas e o jogo, sem montar")
    parser.add_argument("--sim", action="store_true", help="responde sim às perguntas")
    arguments = parser.parse_args()
    LOG.parent.mkdir(exist_ok=True)
    version = (ROOT / "version.txt").read_text("utf-8").strip()
    LOG.write_text("", "utf-8")
    say(f"Victory-Nx {version}")
    load_tested()
    try:
        folders = arguments.pastas
        if not folders:
            try:
                folders = [Path(input("Pasta do jogo (dá para arrastar para cá): ").strip().strip('"'))]
                other = input("Pasta do update 1.02, se for outra (ou só Enter): ").strip().strip('"')
                folders += [Path(other)] if other else []
            except EOFError:
                raise Stop("Indique a pasta do jogo: montar.py PASTA_DO_JOGO [PASTA_DO_UPDATE]") from None
        for folder in folders:
            if not folder.is_dir():
                raise Stop(f"Não é uma pasta: {folder}")
        folders = [folder.resolve() for folder in folders]
        tools = check_tools(arguments.sim)
        sys.path.insert(0, str(ROOT / "recomp"))
        chosen, data = check_game(folders, arguments.sim)
        if arguments.conferir:
            say("Conferido: dá para montar.")
            return
        card = arguments.cartao.resolve() / "switch/victory-nx"
        if any(card.is_relative_to(folder) for folder in folders):
            raise Stop("O resultado ficaria dentro da pasta do jogo. Escolha outro lugar em --cartao.")
        translate(chosen)
        say("Compilando para o Switch. Na primeira vez demora, conforme o computador...")
        if tools.run(tools.bash, "boot/build.sh", OUT.relative_to(ROOT).as_posix(), "jogo"):
            raise Stop("A compilação falhou. O que aconteceu está acima.")
        files = {"jogo.nro": OUT / "jogo.nro"} | {f"jogo/{name}": file for name, file in data.items()}
        if arguments.lossless:
            if tools.run(tools.bash, "video/frames/build.sh", "--pack", arguments.lossless.resolve().as_posix()):
                raise Stop("Não consegui preparar os quadros gerados com essa Lossless.dll.")
            files["limitlessnx-network.pack"] = ROOT / "out/frames/limitlessnx-network.pack"
        say(f"Copiando para {card}")
        copy(files, card)
    except Stop as problem:
        say(f"\nPAROU: {problem}\n\nTudo o que apareceu também está em {LOG}")
        sys.exit(1)
    except KeyboardInterrupt:
        say("\nCancelado.")
        sys.exit(1)
    say(f"\nPronto: {card}")
    if arguments.cartao.resolve() == ROOT / "out/cartao":
        say("Copie a pasta switch de dentro de out/cartao para a raiz do cartão SD.")
    say("Isto tem partes do jogo dentro: é só para o seu console. Não publique nem envie a ninguém.")


if __name__ == "__main__":
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(errors="replace")
    main()
