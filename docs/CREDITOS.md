# Créditos e licenças

O que já foi reaproveitado:

| Arquivo | Origem |
|---|---|
| `src/event_flag.c` | Adaptado de `port/src/runtime_tlg.c` do gr2_pc, de HayatoG |
| `src/offline_services.c` | Códigos de erro, estruturas e ordem das chamadas conforme o shadPS4 |
| `pc/core_hooks.c` | Escrito para os pontos de encaixe do ps4_core, de HayatoG |
| `switch/demand.c`, `switch/demand_switch.c` | Ideia e uso do kernel conforme `switch/source/lazy_mem.c` do OlympusPort, de KaueSantosOFC |
| `switch/demand_entry.S` | Adaptado de `switch/source/lazy_mem_entry.s` do OlympusPort, de KaueSantosOFC |
| `switch/graphics.c` | Sequência de início do deko3d conforme o exemplo `deko_basic` do [switch-examples](https://github.com/switchbrew/switch-examples), de fincs e contribuidores do devkitPro |
| `recomp/instructions.py`, `recomp/simd.py` | Adaptados de `recompiler.py` e `simd.py`, em `tools/x64recomp` do OlympusPort, de KaueSantosOFC |
| `recomp/ehframe.py`, `recomp/jumptables.py` | De `tools/x64recomp` do OlympusPort, de KaueSantosOFC. Mudado aqui: um salto pelo mesmo registrador, mas com outro valor, não é mais um `switch` |
| `recomp/functions.py` | Adaptado de `scripts/add_missing_functions.py` e `scripts/add_cluster_auto.py` do OlympusPort, de KaueSantosOFC |
| `recomp/ps4.py` | Adaptado de `port/scripts/prepare.py` (também a leitura do SELF já decifrado), `link_libc.py` e `link_modules.py` do ps4_core, de HayatoG, com as regras de relocação e de variáveis de thread de `src/core/kernel/dynlib.cpp` do shadPS4 |
| `recomp/runtime/` | `x64ctx.c`, `x64ctx.h` e `x64simd.h` adaptados do OlympusPort, de KaueSantosOFC |
| `boot/guest_thread.c`, `boot/guest_memory.c`, `boot/boot.c` | Comportamento e códigos de erro conforme `port/src` do ps4_core, de HayatoG. O restante do sistema é o próprio ps4_core, compilado do submódulo sem mudanças |
| `boot/events.c`, `boot/video.c`, `boot/movie.c` | Comportamento, estruturas e códigos de erro conforme `src/core/libraries` do shadPS4 (`kernel/equeue`, `videoout` e `avplayer`) |
| `boot/film.c` | Uso do decodificador do console conforme `src/runtime_videodec.c` do OlympusPort, de KaueSantosOFC; tamanhos e tempos dos quadros conforme `avplayer` do shadPS4 |
| `boot/gnm.c` | Pacotes que cada função escreve conforme `gnmdriver.cpp` e `gnmdriver_init.h`, em `src/core/libraries/gnmdriver` do shadPS4 |
| `boot/gpu.c` | Ideia de percorrer os comandos sem desenhar conforme `switch/source/hle_gnm.c` do OlympusPort, de KaueSantosOFC; pacotes conforme `src/video_core/amdgpu` do shadPS4 |
| `boot/census.c` | Registradores e cabeçalho dos shaders conforme `src/video_core/amdgpu` do shadPS4 |
| `boot/pad.c`, `boot/audio.c` | Comportamento e códigos de erro conforme `port/src/runtime_pad.c` e `runtime_audio.c` do ps4_core, de HayatoG |
| `boot/switch/host.c` | Botões conforme `switch/source/hle_pad.c` e fila do som conforme `switch/source/hle_audio.c` do OlympusPort, de KaueSantosOFC |
| `boot/fps.h`, `boot/switch/fps.c` | Escritos para este projeto. A ordem dos campos do bloco é a que o [Status Monitor](https://github.com/masagrator/Status-Monitor-Overlay) (GPL-2.0) lê, de masagrator, também na versão de [ppkantorski](https://github.com/ppkantorski/Status-Monitor-Overlay); os números dos comandos são os do [SaltyNX](https://github.com/masagrator/SaltyNX), de masagrator, a partir do original de shinyquagsire23. Nenhum código do SaltyNX foi copiado |
| `boot/mix.c` | Como 8 canais viram 2 conforme `switch/source/hle_audio.c` do OlympusPort, de KaueSantosOFC |
| `shaders/translate.cpp` | Adaptado de `gow3_shader.cpp` e `gow3_render_dk.cpp`, em `switch/gpulib/shim` do OlympusPort, de KaueSantosOFC, com partes de `vk_pipeline_cache.cpp` do shadPS4 |
| `shaders/saved.cpp` | Escrito para este projeto; a escolha do que guardar de cada shader segue `vk_pipeline_serialization.cpp` do shadPS4 |
| `shaders/support.cpp` | Adaptado de `switch_log.cpp`, `switch_fs_stubs.cpp` e `switch_boost_throw.cpp`, em `switch/gpulib/shim` do OlympusPort, de KaueSantosOFC |
| `video/texture.cpp` | Adaptado de `switch/gpulib/shim/gow3_texture.cpp` do OlympusPort, de KaueSantosOFC, que segue `tiling.comp` e `image_info.cpp` do shadPS4 |
| `video/draw.cpp`, `video/corners.h` | Adaptados de `gow3_render.cpp`, `gow3_render_dk.cpp` e `gow3_render_common.cpp` (`switch/gpulib/shim` do OlympusPort, de KaueSantosOFC), com as regras do shadPS4 |
| `shaders/bounds.h` | Ideia de limitar os lugares calculados conforme `BoundStorageAccesses`, em `switch/gpulib/shim` do OlympusPort, de KaueSantosOFC; o código foi escrito para este projeto |
| `video/fault.h` | Leitura do erro da placa conforme `gow3_dk_sys.cpp` e `gow3_render_dk.cpp`, em `switch/gpulib/shim` do OlympusPort, de KaueSantosOFC, e o deko3d, de fincs (zlib); que o sistema fecha o programa depois, e que `dkCmdBufBindVtxBuffers` escreve mais do que reserva, também foi achado pelo OlympusPort |
| `video/commands.h` | O defeito do deko3d 0.5.0 e a ideia da correção são do [Ounce2NX](https://github.com/traumzip/Ounce2NX) (MIT, `third_party/deko3d/o2n-deko3d.patch`), de traumzip e contribuidores; o código daqui foi escrito para este projeto |
| `video/filter.h` | Adaptado do FSR 1 (`ffx_fsr1.h`, AMD FidelityFX Super Resolution 1.0), da Advanced Micro Devices, Inc. (MIT; o aviso está no arquivo), pela cópia do shadPS4 no OlympusPort |
| `video/filter.h` (SGSR) | Adaptado do [Snapdragon Game Super Resolution 1](https://github.com/SnapdragonGameStudios/snapdragon-gsr) (`sgsr1_shader_mobile_edge_direction.frag`, commit `d926f074`), da Qualcomm Innovation Center, Inc. (BSD-3-Clause; o aviso está no arquivo) |
| `video/filter.h` (nitidez e contornos do FSR) | As ideias do bilinear com nitidez em uma etapa e de achar os contornos uma vez por ponto da imagem são do [Ounce2NX](https://github.com/traumzip/Ounce2NX) (MIT, `upsharp_fsh.glsl` e `upeasa_fsh.glsl`), de traumzip e contribuidores; o código daqui foi escrito para este projeto |
| `shaders/patches/control_flow.patch` | Correções do shadPS4, commit `620a7e1` |
| `shaders/patches/user_data.patch` | Correção nossa em `switch/gpulib/shim/xbyak_interp.cpp` do OlympusPort, de KaueSantosOFC |
| `shaders/patches/max_f64.patch` | Mudança nossa em `frontend/translate/vector_alu.cpp` do shadPS4 (V_MAX_F64 com inteiros de 32 bits) |
| `shaders/patches/degamma.patch` | Mudança nossa em `ir/passes/resource_patching_pass.cpp` do shadPS4 (sRGB pedido na leitura, feito pela placa quando ela sabe) |
| `shaders/patches/four_at_once.patch` | Mudança nossa em `backend/spirv/emit_spirv_context_get_set.cpp` do shadPS4 (quatro números de um buffer lidos e gravados de uma vez) |
| `shaders/uam/uam.cpp` | Adaptado de `switch/uam/gow3_uam.cpp` do OlympusPort, de KaueSantosOFC |
| `shaders/uam/ounce2nx.patch` | Otimizações e correções do [Ounce2NX](https://github.com/traumzip/Ounce2NX) (MIT, `tools/shaders/uam/o2n-uam.patch`), de traumzip e contribuidores, para o Mesa (MIT) que vem no UAM; ficou de fora o que é só dos programas do Switch 2 e das ferramentas deles, e as mudanças que só aceleram a compilação; entrou a marca que desliga as otimizações, para comparar (versão 0.1.7) |
| `shaders/uam/patches/` | Do projeto, para o Mesa (MIT) que vem no UAM; a ideia é a do `mul_zero_wins` do próprio Mesa |
| `external/limitlessnx/` | [limitlessNX](https://github.com/traumzip/Ounce2NX/tree/main/third_party/limitlessnx), do Ounce2NX, commit `26325aa4`, sem mudanças: gerador de quadros para deko3d (MIT, o aviso está na pasta), dos contribuidores do limitlessNX. Não traz nada do Lossless Scaling |
| `video/frames/pack.py` | Usa o conversor do limitlessNX (MIT), na ordem de `convert.py` |
| `shaders/uam/build.sh` | Conforme os `meson.build` do UAM, de fincs, e `tools/uam_build/build_switch.py` do OlympusPort, de KaueSantosOFC |
| `tests/recomp/forms.py`, `tests/recomp/native.c` | Ideia do teste contra a CPU conforme `tools/x64recomp/tests/difftest.py` do OlympusPort, de KaueSantosOFC |

Todo arquivo reaproveitado mantém a origem no cabeçalho e entra nesta tabela.

O ícone (`docs/imagens/`) foi desenhado para este projeto, só com formas, sem fontes nem imagens do jogo.

## Projetos de referência

| Projeto | Autor | Licença | Commit lido | Uso previsto |
|---|---|---|---|---|
| [OlympusPort](https://github.com/KaueSantosOFC/OlympusPort) | KaueSantosOFC | GPL-2.0-or-later; componentes de terceiros têm licenças próprias | `738638b` | Base principal: tradutor x86 para C, runtime do Switch e vídeo em deko3d |
| [shadPS4](https://github.com/shadps4-emu/shadPS4) | shadPS4 Emulator Project | GPL-2.0-or-later | `620a7e1` | Tradução de GPU e shaders; referência das funções do sistema |
| [bloodborne_pc (bbport)](https://github.com/deadinside28/bloodborne_pc) | deadinside28 e contribuidores do bbport | GPL-2.0-or-later, com partes GPL-3.0-or-later e MIT | `0fc2921` | Runtime, modelo de memória da GPU, análise para ARM64 |
| [SpartanPort](https://github.com/FelipePrado0/SpartanPort) | FelipePrado0 e contribuidores | GPL-2.0-or-later | `f341862` | Runtime e correções |
| [ps4_core](https://github.com/HayatoG/ps4_core) | HayatoG | GPL-2.0-or-later | `404c589` | Base do runtime |
| [gr2_pc](https://github.com/HayatoG/gr2_pc) | HayatoG | GPL-2.0-or-later (em `port/`) | `a2e69a1` | Event flags, ErrorDialog e NP |
| [mesa-switch](https://github.com/danfromtico/mesa-switch) | danfromtico, Mesa Switch port contributors e autores do Mesa | MIT na parte do Horizon; outras licenças por componente | `4a04094` | Driver Vulkan NVK no Switch |
| [J-Stars-Victory-VS-PC](https://github.com/krixsan/J-Stars-Victory-VS-PC) | krixsan | MIT (o repositório não traz código-fonte) | `690f8b9` | Só referência de comportamento |
| [Ounce2NX](https://github.com/traumzip/Ounce2NX) | traumzip e contribuidores | MIT; componentes de terceiros têm licenças próprias | ramo `main`, 24/12/2026 | Defeitos do deko3d e do UAM; otimizações do compilador de shaders; gerador de quadros |
| [tlou-nx](https://github.com/LoLrD/tlou-nx) | LoLrD | GPL-3.0-or-later | ramo principal, 27/12/2026 | Só ideias, nenhum código: a interface como a diferença entre a cena antes dela e a imagem pronta, e quando não gerar quadros |

Linhagem: o ps4_core começou como cópia do gow3_pc, hoje SpartanPort, que deriva do port de Windows do bloodborne_pc feito por [Supermedo](https://github.com/Supermedo/bloodborne_pc), que por sua vez deriva do bbport de deadinside28. A camada de GPU de todos vem do shadPS4.

O OlympusPort também deriva do SpartanPort e traz partes do [GOW3rehooked](https://github.com/cuesta4/GOW3rehooked), de cuesta4 (GPL-2.0-or-later). Se algum desses trechos for aproveitado, cuesta4 também deve ser creditado. A lista completa de terceiros está no `THIRD_PARTY_NOTICES.md` do OlympusPort e deve acompanhar o que for copiado.

O bbport pede que quem reutilizar seu código mantenha os avisos e o arquivo `NOTICE`, e informe a origem com link para o repositório.

O programa do Switch usa [devkitA64 e libnx](https://github.com/switchbrew/libnx) (ISC; a fonte da tela vem da libnx) e [deko3d](https://github.com/devkitPro/deko3d) (zlib), de fincs, Switchbrew e devkitPro.

Os filmes são lidos e decodificados pelo [FFmpeg](https://ffmpeg.org), dos desenvolvedores do FFmpeg, no pacote `switch-ffmpeg` do devkitPro, com o decodificador do console (nvtegra) de averne e o [dav1d](https://code.videolan.org/videolan/dav1d) (BSD-2-Clause), da VideoLAN. Esse pacote é montado como GPL-3.0-or-later. O código daqui continua GPL-2.0-or-later, que aceita a combinação, mas um `.nro` compilado com ele só pode ser distribuído nos termos da GPL 3. Junto vão mbedTLS (Apache-2.0 ou GPL-2.0-or-later), libssh2 (BSD-3-Clause), bzip2 e zlib.

O tradutor lê as instruções com o [iced-x86](https://github.com/icedland/iced) (MIT), de 0xd4d e contribuidores, que cada pessoa instala à parte.

O tradutor de shaders é o recompilador do shadPS4, na versão que o OlympusPort adaptou para o Switch. Ele é compilado a partir de um clone do OlympusPort, que cada pessoa faz à parte, e leva junto:

| Projeto | Autor | Licença |
|---|---|---|
| [sirit](https://github.com/shadps4-emu/sirit) | sirit | BSD-3-Clause |
| [SPIRV-Headers](https://github.com/KhronosGroup/SPIRV-Headers) | Khronos Group | MIT |
| [SPIRV-Cross](https://github.com/KhronosGroup/SPIRV-Cross) | Arm e contribuidores | Apache-2.0 ou MIT; aqui, MIT |
| Cabeçalhos de registradores GCN | AMD | MIT |
| [half](https://half.sourceforge.net) | Christian Rau | MIT |
| [Boost](https://www.boost.org) | contribuidores do Boost | BSL-1.0 |
| [{fmt}](https://github.com/fmtlib/fmt) | Victor Zverovich e contribuidores | MIT |
| [magic_enum](https://github.com/Neargye/magic_enum) | Daniil Goncharov | MIT |

Quem publicar um `.nro` compilado precisa levar junto os avisos dessas licenças.

O [UAM](https://github.com/devkitPro/uam) (zlib, com partes do Mesa em MIT), de fincs, compila os shaders para a placa do Switch. O que vai dentro do programa é o do OlympusPort, com as correções dele. Para montá-lo são usados flex, bison e [Mako](https://www.makotemplates.org/).

Ferramentas usadas na análise: Ghidra (Apache-2.0). Os nomes das funções vêm da lista pública de NIDs do shadPS4.

Victory-Nx é um projeto não oficial. J-Stars Victory VS+, PlayStation e Nintendo Switch são marcas dos respectivos donos. Bandai Namco, Spike Chunsoft, Shueisha, Sony e Nintendo não participam dele nem o apoiam.
