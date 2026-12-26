#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Runs the program of game.c on the PC: what it does with the system, and what is said of one that stops."""
import os
import shutil
import subprocess
import sys
from pathlib import Path

exe, image, folder = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(), Path(sys.argv[3])
# What the program is asked to do, how it has to end and what the report has to say
CASES = [(None, 0, ["o programa terminou: 0", "primeiro quadro entregue à tela: 1920x1080", "tela: 120 quadros entregues",
                    "121 quadros,", "1 desenhos", " 0 comandos desconhecidos", "filmes: 1", "som: porta 0, 94 envios (ninguém toca), o mais alto 0.", "som: porta 1, 94 envios",
                    "arquivo: /app0/dados.bin\n", "leituras: ", " 0 com erro, ", "  de dados.bin: ", " 0x0+", " 0xa+0", "memória usada de verdade: ", "medida: 121 quadros, 1 desenhos", "adiantar o jogo: ", "medida: shaders ps: 1, 64 bytes", "medida: shaders vs: 1, 64 bytes",
                    "medida: traduções de shaders: 2, com erro: 0, ",
                    "medida: tipos de primitiva: 1\n  4: 1 desenhos", ": 1280x720, formato 10, número 0, ordem 0, amostras 1, organização 14: 1",
                    "medida: texturas: 1\n", "esperas, ms por quadro:", "sonos de 'principal', em ms por quadro: ", " vezes, pede ","quadros de 'principal', em ms: ", ": trabalha ", "formato 10, número 0, organização 8, tipo 9: 1 texturas"]),
         ("a", 3, ["PAROU: função que ainda não existe", "scePadSetLightBar", "retornos: ", "sceKernelOpen sceKernelRead sceKernelClose"]),
         ("q", 3, ["PAROU: quebrou ao escrever em 0x1230"]),
         ("g", 3, ["PAROU: quebrou ao escrever em 0x1230", "na placa de vídeo, fila 0, comando 0x37"]),
         ("w", 4, ["o tempo acabou: 2", "thread 'principal': espera condition variable 'nunca'", "scePthreadCondWait"]),
         ("l", 4, ["o tempo acabou: 2", "thread 'principal': rodando", "threads que já terminaram: 0"]),
         ("s", 7, ["o sistema encerrou o programa: 7"]),
         ("f", 0, ["o sistema encerrou o programa: "])]
film = sys.argv[4] if len(sys.argv) > 4 else None
if film:
    CASES[0][2].extend(["filme: /app0/filme.mp4: h264, 1920x1080, 30.00 quadros por segundo, 3.0 s; som: aac, 2 canais, 44100 Hz", "filme: /app0/filme.mp4: 90 quadros decodificados, "])
else:
    CASES[0][2].append("filme: /app0/filme.mp4: tela preta")
shutil.rmtree(folder, ignore_errors=True)
game, user = folder / "jogo", folder / "usuario"
(game / "pasta").mkdir(parents=True)
size = 3 << 20
(game / "dados.bin").write_bytes(bytes((i * 7 + (i >> 8)) & 255 for i in range(size)))
if film:
    shutil.copy(film, game / "filme.mp4")
for mode, status, expected in CASES:
    if mode:
        (game / "modo.txt").write_text(mode)
    result = subprocess.run([exe, image, game, user, "2" if mode in ("w", "l") else "50"], capture_output=True, timeout=60,
                            env={**os.environ, "MEDIR": str(folder / "shaders")})
    text = result.stdout.decode("utf-8", "replace") + result.stderr.decode("utf-8", "replace")
    text = text.replace("\r\n", "\n")
    wrong = [part for part in expected if part not in text]
    wrong += [f"{line[:60]}... ({len(line)} letras)" for line in text.split("\n") if "últimas funções" in line and len(line) > 1000]
    if (mode != "f" and result.returncode != status) or wrong:
        sys.exit(f"{text}\nsistema do jogo: caso {mode}, saída {result.returncode} (esperada {status}), faltou {wrong}")
print(f"sistema do jogo: {len(CASES)} casos ok")
