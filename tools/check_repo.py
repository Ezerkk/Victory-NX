#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Keeps game files, and anything generated from them, out of the repository.

check_repo.py --staged        what the next commit would add (pre-commit hook)
check_repo.py --all           every file in the index (CI)
check_repo.py --message FILE  the commit message (commit-msg hook)
"""
import re, subprocess, sys
from pathlib import PurePosixPath

MAX_SIZE = 2 * 1024 * 1024
EXTENSIONS = set("""pkg cpk prx sprx sfo plt bin elf self sdat edat psarc mp4 m2ts srd pcg vcg gcg ccg awb acb acf hca adx
    usm at9 dds gnf nro nso nca nsp xci nacp dksh spv dump rap""".split())
NAMES = {"keystone", "param.sfo", "npbind.dat", "nptitle.dat"}
IMAGES = set("png jpg jpeg gif bmp tga webp ico".split())
IMAGE_MAGIC = (b"\x89PNG", b"\xff\xd8\xff", b"GIF8", b"DDS ")
IMAGE_FOLDER = "docs/imagens/"  # our own pictures only: game art is as protected as game code
FOLDERS = {"out", "generated", "game", "dump", "sce_module", "sce_sys", "shader_cache", "jogo + update"}
MAGIC = [(0, b"\x7fELF", "ELF"), (0, b"\x4f\x15\x3d\x1d", "SELF"), (0, b"\x7fCNT", "PKG"), (0, b"CPK ", "CPK"),
         (0, b"\x00PSF", "SFO"), (4, b"ftyp", "MP4"), (16, b"NRO0", "NRO"), (0, b"NSO0", "NSO"), (0, b"@UTF", "CRI"),
         (0, b"AFS2", "CRI"), (0, b"HCA\x00", "HCA"), (0, b"CRID", "USM"), (0, b"DKSH", "DKSH"),
         (0, b"\x03\x02\x23\x07", "SPIR-V")]


def problem(path, head, size):
    """Why this file cannot be committed, or None."""
    p = PurePosixPath(path.lower())
    if p.name in NAMES or p.name.startswith(("eboot", "boot-linked")):
        return "nome de arquivo do jogo"
    if p.suffix[1:] in EXTENSIONS:
        return f"extensao {p.suffix} bloqueada"
    for part in p.parts[:-1]:
        if part in FOLDERS:
            return f"pasta '{part}' bloqueada"
    for offset, magic, kind in MAGIC:
        if head[offset:offset + len(magic)] == magic:
            return f"conteudo {kind}"
    if (p.suffix[1:] in IMAGES or head.startswith(IMAGE_MAGIC)) and not path.startswith(IMAGE_FOLDER):
        return f"imagem fora de {IMAGE_FOLDER}"
    if size > MAX_SIZE:
        return f"{size} bytes, limite {MAX_SIZE}"
    return None


def bad_message(text):
    """Commits are credited to people only (project rule)."""
    if re.search(r"^co-authored-by:.*(claude|anthropic)", text, re.I | re.M) or re.search(r"generated with .*claude", text, re.I):
        return "a mensagem credita uma ferramenta como autora"
    return None


def git(*args):
    return subprocess.run(["git", *args], check=True, capture_output=True).stdout


def index_files(staged):
    if staged:
        names = git("diff", "--cached", "--name-only", "--no-renames", "--diff-filter=ACMT", "-z").split(b"\0")
        wanted = {n for n in names if n}
    for entry in git("ls-files", "--stage", "-z").split(b"\0"):
        if not entry:
            continue
        info, name = entry.split(b"\t", 1)
        mode, sha, _ = info.split()
        if mode == b"160000" or (staged and name not in wanted):  # submodule: only a commit id
            continue
        yield name.decode("utf-8", "replace"), sha.decode()


def main(argv):
    if len(argv) == 2 and argv[0] == "--message":
        with open(argv[1], encoding="utf-8", errors="replace") as f:
            why = bad_message(f.read())
        if why:
            print(f"Commit barrado: {why}.", file=sys.stderr)
        return 1 if why else 0
    if argv not in (["--staged"], ["--all"]):
        print(__doc__, file=sys.stderr)
        return 2
    bad = []
    for path, sha in index_files(argv == ["--staged"]):
        data = git("cat-file", "blob", sha)  # the indexed content, not the working copy
        why = problem(path, data[:64], len(data))
        if why:
            bad.append(f"  {path}: {why}")
    if bad:
        print("Commit barrado: arquivos do jogo, ou gerados a partir dele, nao entram no repositorio.\n" + "\n".join(bad),
              file=sys.stderr)
    return 1 if bad else 0


if __name__ == "__main__":
    if hasattr(sys.stderr, "reconfigure"):
        sys.stderr.reconfigure(encoding="utf-8", errors="replace")
    sys.exit(main(sys.argv[1:]))
