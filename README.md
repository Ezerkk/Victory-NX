# Victory-Nx

<img src="docs/imagens/icone.jpg" width="128" alt="Ícone do Victory-Nx">

Port não oficial de **J-Stars Victory VS+** (PS4, CUSA01593, update 1.02) para o **Nintendo Switch** desbloqueado.

> **Nenhum arquivo do jogo está aqui**, nem nada gerado a partir dele. Quando o port funcionar, cada pessoa vai gerar a própria versão no seu computador, com o dump do próprio console.

## Estado

Em desenvolvimento inicial. **Ainda não está pronto para jogar:** o jogo já mostra menus e lutas, com som, a uns 28 a 30 quadros por segundo nas lutas, com quedas nas cenas pesadas (portátil em 720p, placa de vídeo a 460 MHz). Os textos e as legendas saem em português do Brasil.

- [x] Lista de funções do sistema que o jogo usa ([docs/IMPORTS.md](docs/IMPORTS.md))
- [x] As 47 funções que faltavam no PS4 Core, com testes
- [x] Versão de PC compila, e todas as 383 funções do sistema que o jogo importa têm resposta
- [x] Programa de teste no Switch: imagem com deko3d e testes das 47 funções funcionam no console
- [x] Memória sob demanda no Switch, testada no console
- [x] Tradutor de x86-64 para C, comparado com a CPU do PC instrução por instrução
- [x] O mesmo teste do tradutor passando no console
- [x] Ordem da memória entre threads no código traduzido, testada entre núcleos no console
- [x] Velocidade do código traduzido, primeira parte: registradores em variáveis, leituras ordenadas e vetores (2,2 vezes mais rápido no console)
- [x] Leitura do formato de executável do PS4 (relocações, imports, módulos e variáveis de thread), testada no PC e no console com um programa feito para isso
- [x] Todas as instruções do executável do jogo têm tradução
- [x] As das duas bibliotecas que vêm com o jogo também, menos 3 de uma função (contas de 80 bits iguais às do PC no console)
- [ ] Jogo rodando no PC, como referência
- [x] Tradução do código do jogo para C
- [x] Esse código compilado para o Switch
- [x] Ligação com as funções do sistema: memória, threads, arquivos e relógios, testada no PC e no console com um programa feito para isso
- [x] Tela, placa de vídeo, som, controle e filmes ainda sem imagem e sem som: o programa é atendido e segue em frente. Testado no PC e no console com um programa feito para isso
- [x] Som: as saídas do programa são misturadas em estéreo e tocadas no Switch. Confirmado no console com o jogo: músicas, vozes e efeitos
- [x] Jogo no laço principal, no PC, sem imagem: 3.592 quadros entregues, a 30 por segundo
- [x] Desenhos, com um teste de pontos (texturas, misturas, profundidade, recortes) que passou no console
- [x] Jogo no laço principal, no Switch, sem imagem: 5 minutos sem parar, 410 MiB de memória, de 20 a 30 quadros por segundo
- [x] Tradutor de shaders do PS4 para o Switch, testado no console com shaders escritos para isso; os 1.086 que o jogo mostrou no PC, em duas medições, traduzem e compilam
- [x] Vídeo do jogo com deko3d: menus e lutas
- [x] Filmes, com o decodificador de vídeo do próprio console: o de abertura do jogo aparece inteiro no Switch
- [x] Quadro mandado à placa em pedaços, e os pontos que não mudam guardados nela
- [x] Profundidade limpa de uma vez, em vez de com um retângulo
- [x] Multiplicação antiga do PS4 ("zero vence") com uma instrução só, em vez de várias
- [x] Uma luta completa
- [x] Resolução, filtros e idioma num menu por cima do jogo, e troca sozinha entre portátil e TV
- [ ] 30 quadros por segundo sem quedas, e depois 60

## Como vai funcionar

O código x86-64 do jogo é traduzido antes, no PC, e compilado para o processador ARM do Switch. Funções próprias substituem as bibliotecas do PS4, e os comandos de vídeo são convertidos para o deko3d. Não é um emulador.

## Pastas

| Pasta | Conteúdo |
|---|---|
| `src/` | Funções do sistema usadas no PC e no Switch |
| `pc/` | Ligação com o PS4 Core, para a versão de referência no PC |
| `recomp/` | Tradutor de x86-64 para C e o que o código traduzido usa |
| `boot/` | O que um programa traduzido precisa para rodar: memória, threads, tela, placa de vídeo, som, controle e ligação com o PS4 Core, no PC e no Switch |
| `shaders/` | Tradutor de shaders do PS4 para o Switch |
| `video/` | A placa de vídeo do PS4 na do Switch: lê as texturas e faz os desenhos com deko3d |
| `switch/` | Programa de teste e memória sob demanda para o Switch |
| `external/ps4_core` | PS4 Core, como submódulo |
| `external/limitlessnx` | limitlessNX, o gerador de quadros do Ounce2NX, sem mudanças |
| `tools/` | Bloqueio de arquivos do jogo |
| `tests/` | Testes |

## Desenvolver

Depois de clonar, ative a verificação que impede enviar arquivos do jogo por engano:

```sh
git config core.hooksPath .githooks
```

Para testar, é preciso Python 3.12 ou mais novo e GCC ou Clang. Com o devkitPro instalado, o código também é compilado para o Switch.

```sh
bash tests/run.sh
```

### Tradutor

`recomp/recomp.py` transforma um programa x86-64 em C, que é compilado para o Switch. O teste dele monta milhares de instruções, traduz alguns programas pequenos escritos para isso e compara tudo com a CPU do PC. Precisa de um PC com AVX, Clang e LLD no `PATH`, e do iced-x86:

```sh
pip install -r recomp/requirements.txt
bash tests/recomp/build.sh
```

`recomp/compile.sh PASTA NOME` compila para o Switch o que o tradutor escreveu e diz o que ainda falta para ligar. Rodar de novo só compila o que mudou. Com `LDAR=1`, também em `boot/build.sh`, as leituras não são encadeadas: fica mais lento e serve para comparar.

Cada função traduzida guarda os registradores em variáveis, que o compilador põe nos registradores do processador, e só os devolve à memória quando outra função vai olhar para eles ([recomp/registers.py](recomp/registers.py)). De uma função traduzida para outra, os registradores passam como argumentos e resultado de C; o tradutor olha o programa inteiro para saber o que cada uma lê, muda e devolve como estava, e deixa de guardar o que ninguém lê ([recomp/calls.py](recomp/calls.py)). O teste `tests/recomp/between.sh` inventa 400 programas que se chamam de todo jeito e compara a tradução com a CPU do PC.

O x86 mostra as gravações de um núcleo aos outros na ordem do programa, e o ARM não. Por isso o tradutor põe barreiras no código, só onde outra thread poderia notar a diferença ([recomp/order.py](recomp/order.py)). O teste vigia cada acesso dos programas no PC e troca mensagens entre núcleos no console. Quando dá, uma leitura não usa barreira nenhuma: o endereço dos acessos seguintes passa a depender dela, o que o ARM respeita e custa menos. E uma leitura cujo valor nunca decide nada (um desvio, uma chamada, uma repetição) não pode ser o aviso de outra thread, então só as gravações esperam por ela ([recomp/decide.py](recomp/decide.py)). Isso supõe um programa sem corridas de dados.

Em cada barreira o ARM espera o que veio antes dela chegar da memória, uma espera depois da outra; a CPU do PS4 faz esses pedidos ao mesmo tempo. Por isso o tradutor avisa antes quais endereços serão lidos ou gravados logo depois ([recomp/soon.py](recomp/soon.py)). Só entra o que será usado com certeza, porque os outros atrapalhavam. O aviso não muda nenhum resultado. Com `NOT_SOON=1` na compilação, ele fica de fora, para medir o que rende.

A biblioteca C do PS4 faz contas de 80 bits (x87), que o ARM não tem. Elas são feitas só com inteiros, com o mesmo resultado da CPU até o último bit ([recomp/runtime/x64fpu.c](recomp/runtime/x64fpu.c)).

Um programa do PS4 entra já como ELF legível, com os módulos que vão junto dele ([recomp/ps4.py](recomp/ps4.py)):

```sh
python recomp/recomp.py PROGRAMA.elf PASTA --with MODULO.elf --name NOME
```

Cada função que o programa importa do sistema vira um lugar na imagem, e quem a carrega diz qual função nativa fica atrás dele ([recomp/runtime/x64image.h](recomp/runtime/x64image.h)). O teste monta um programa e um módulo nesse formato, com nomes inventados, e compara as respostas com as do mesmo código compilado direto.

Com `--check` no lugar da pasta de saída, o tradutor só lista o que há no programa, sem gerar código.

O resultado da tradução de um jogo é derivado do jogo: não publique.

### Shaders

Os shaders do PS4 são programas para outra placa de vídeo. O recompilador do shadPS4, na versão do OlympusPort, lê cada um e escreve SPIR-V; o SPIRV-Cross transforma isso em GLSL, e o UAM, do devkitPro, compila o GLSL para a placa do Switch. O código dele não fica aqui:

```sh
git clone https://github.com/KaueSantosOFC/OlympusPort external/OlympusPort
git -C external/OlympusPort checkout 738638bb
pip install mako
bash tests/shaders/build.sh    # traduz os shaders de tests/shaders, escritos para o teste
```

O teste também precisa do Clang, que monta o código da placa do PS4, e de flex e bison, que montam o UAM ([shaders/uam/](shaders/uam)): ele vai dentro do programa, para o console compilar os shaders sozinho. No console, o programa de teste roda os shaders compilados no PC e depois os mesmos traduzidos e compilados ali, e confere cada número e cada ponto da imagem. O compilador leva as otimizações do Ounce2NX. `bash tests/uam/build.sh` prova que elas não mudam o resultado: roda no PC o código da placa, com e sem elas, com as mesmas entradas, e confere se cada instrução espera o bastante pelas anteriores. No console, o programa de teste desenha as mesmas cenas dos dois jeitos, compara cada ponto com o que sai quando cada instrução espera por todas as outras e mede o tempo.

O que o console traduz e compila fica no cartão, na pasta `shaders`: os shaders prontos em `modules.pack` e o resultado da tradução em `translations.pack` ([shaders/saved.h](shaders/saved.h)). Na vez seguinte nada disso é refeito. O segundo arquivo recomeça sozinho quando algum fonte do tradutor muda, e uma tradução só é guardada se voltar igual depois de lida. A pasta pode ser apagada a qualquer momento: só faz a próxima vez demorar.

Com o OlympusPort no lugar, a medição do PC (`MEDIR`, abaixo) também traduz cada shader novo do programa, com os registradores daquele momento, e diz quantos falharam e por quê. Depois, `bash shaders/compile.sh PASTA` compila todos para a placa do Switch.

### Botões do Switch

O jogo mostra os botões do controle do PS4. Na hora de enviar essas texturas à placa, entram no lugar os do Switch que ficam na mesma posição: × vira B, ○ vira A, □ vira Y, △ vira X, L1 e R1 viram L e R, L2 e R2 viram ZL e ZR, R3 vira o analógico direito apertado e OPTIONS vira +. Os desenhos são deste projeto, feitos por fórmula em [video/buttons.h](video/buttons.h), e os arquivos do jogo não mudam. No quiz das telas de carregamento os quatro botões fazem parte do desenho do cronômetro, e só o lugar deles é trocado. Um ícone que ainda não está na lista de lá continua como no PS4; uma foto pedida à mão guarda a textura dele com o nome que a lista usa.

### Gerador de quadros

O [limitlessNX](external/limitlessnx) faz um quadro entre dois outros, com a rede do Lossless Scaling. No jogo ele é a opção "Quadros gerados" do menu, que começa desligada: o jogo continua a 30 por segundo e a tela mostra 60. Nada do Lossless Scaling está aqui: cada pessoa prepara o arquivo no próprio PC, com a `Lossless.dll` (3.2.2 ou 3.3) da própria cópia, e não deve passar adiante nem a DLL nem o resultado:

```sh
bash video/frames/build.sh --pack "PASTA_DO_LOSSLESS_SCALING/Lossless.dll"
```

O `out/frames/limitlessnx-network.pack` vai para a pasta `switch/victory-nx` do cartão. Com ele lá, o programa de teste move uma imagem feita para isso, compara o quadro gerado com o verdadeiro, mede o tempo na placa e guarda as imagens na pasta `quadros`. Este projeto não tem ligação com o Lossless Scaling.

Barras de vida e textos ficam parados enquanto o cenário atrás deles se move, e um quadro gerado os entortaria. Por isso a imagem é copiada antes de a interface ser desenhada por cima, e o que mudou depois disso vai para o gerador como máscara. Quando a câmera corta para outro lugar, a placa percebe que os dois quadros não têm relação, e no lugar do gerado aparece o quadro novo duas vezes. Só há quadro gerado em cenas com profundidade (não em filmes e menus) e com o jogo entre uns 20 e 40 quadros por segundo; depois de uma parada, ele recomeça ([video/between.h](video/between.h)). Cada imagem do jogo aparece uns 17 ms mais tarde. O `jogo.txt` diz quantos foram gerados e quanto tempo levaram na placa, e cada foto ganha uma `-gerado`, com o quadro feito antes dela, e uma `-anterior`, com o do jogo antes desse.

### Rodar um programa traduzido

```sh
bash boot/build.sh PASTA NOME    # gera PASTA/NOME.exe e PASTA/NOME.nro
PASTA/NOME.exe PASTA/image.bin PASTA_DO_PROGRAMA PASTA_DO_USUARIO 60
```

O último número é o tempo máximo, em segundos. No PC não há imagem: a placa de vídeo percorre os comandos sem desenhar (quem desenha, [video/](video), é só do Switch). Também não há som (quem toca é só o Switch): a tela conta os quadros a 59,94 Hz, o som só marca o tempo e cada filme vira meio segundo de tela preta (com `FILMS=1` na montagem e o FFmpeg do MSYS2, ele é decodificado, também sem aparecer). No PC, `BOTOES=XXDXS` aperta um botão por segundo (X, O, Q, T, U, D, L, R; S é OPTIONS; `1` é `XXXS`), e `MEDIR=PASTA` conta o que o programa pede da placa de vídeo e guarda os shaders dele nessa pasta, que também não pode ser publicada. Na primeira função que não existe, o programa para e diz o nome dela e o que cada thread estava fazendo. A pasta do programa só é lida; o que ele grava vai para a do usuário.

No console, + e − juntos saem, e os dois analógicos apertados mostram o que cada thread está fazendo. − com o analógico esquerdo apertado guarda uma foto em `switch/victory-nx/fotos` (as da vez anterior ficam em `fotos-anteriores`). Junto vão, em `fotos/texturas`, as texturas do que está desenhado por cima da cena. Um toque na tela, durante o jogo, deixa a hora no `jogo.txt` com a palavra MARCA, para achar depois o momento de um defeito. Os arquivos do programa ficam em `switch/victory-nx/jogo` no cartão, o que ele grava vai para `switch/victory-nx/dados`, e o texto da tela também fica em `switch/victory-nx/jogo.txt` (o da vez anterior, em `jogo-anterior.txt`). As linhas "quadros de" e "sonos de" dizem, para os quadros rápidos e para os atrasados, quanto a thread principal trabalhou, dormiu e esperou ([boot/pace.h](boot/pace.h)). Se ele quebrar, `boot/where.sh PASTA/switch/NOME.elf LUGAR` diz em que função foi.

Velocidade do console, sempre em modos que o próprio sistema oferece aos programas, sem overclock ([boot/switch/speed.c](boot/switch/speed.c)): no portátil, a placa de vídeo a 460 MHz e a memória a 1600; e, quando um quadro para por mais de 0,1 s à espera de shaders e texturas, o processador a 1785 MHz até ele ficar pronto. O `jogo.txt` diz as frequências a cada 15 s.

O `perfil.txt` diz que funções gastam mais tempo. Copiado para a pasta do programa traduzido (a mesma do `table.c`), ele faz a montagem seguinte pôr essas funções juntas na memória, o que ajuda o processador a achá-las.

Segurar − e apertar o analógico direito abre um menu por cima do jogo ([boot/menu.h](boot/menu.h)). Os direcionais escolhem e mudam na hora, e B salva em `switch/victory-nx/opcoes.txt` ([boot/options.h](boot/options.h)) e fecha. O jogo não para, só deixa de receber os botões. O menu tem:

- **Resolução no portátil e na TV**, uma para cada: 720 e 1080 no começo, ou 1440. Ela muda sozinha ao pôr na dock e ao tirar. O programa continua achando que a tela dele tem 1280x720, então textos e menus ficam no lugar: só as imagens por trás das superfícies da tela é que são maiores ([video/scale.h](video/scale.h)). O resultado vai para a tela com 1280x720 no console e 1920x1080 na TV. A placa de vídeo trabalha muito mais (1440 tem 4 vezes os pontos de 720).
- **Filtro anisotrópico**: o que o jogo pede, ou de 2x a 16x nas texturas que têm versões menores.
- **Filtro da imagem** ([video/filter.h](video/filter.h)): bilinear, nitidez (o bilinear com os detalhes realçados), SGSR 1 da Qualcomm ou FSR 1 da AMD. Os dois últimos aumentam a imagem menor que a tela com contornos mais nítidos. Na de mesmo tamanho os três só realçam os detalhes, e na maior que a tela não fazem nada. O tempo de cada um na placa do console sai no `resultado.txt` do programa de teste.
- **Quadros gerados**: não, no começo, ou sim: um quadro calculado entre cada dois do jogo (veja "Gerador de quadros"). Sem o arquivo no cartão, o menu avisa.
- **Idioma do jogo**: o do console, português do Brasil, inglês, espanhol da América Latina ou francês, que são os que o jogo tem (qualquer outro vira inglês). Ele pergunta o idioma ao sistema quando abre, então vale na próxima abertura.

O Status Monitor consegue mostrar os quadros por segundo e a resolução em que o jogo está sendo desenhado, se o console tiver o [SaltyNX](https://github.com/masagrator/SaltyNX), que cada pessoa instala à parte ([boot/fps.h](boot/fps.h)). O SaltyNX só entra nos jogos da loja, então aqui o próprio programa escreve os números na memória em que o Status Monitor os lê. São os quadros que vão para a tela: com "Quadros gerados" ligado, o número é perto do dobro do que o jogo faz. O `jogo.txt` diz se deu certo, e sem o SaltyNX nada muda.

Se a placa de vídeo parar (um endereço que não existe, por exemplo), o console fecharia o programa. Aqui a fila de desenho é criada de novo e o programa segue, com uns quadros perdidos, mas o sistema fecha o programa uns segundos depois (e não aceita esperar mais de 3 s); o `jogo.txt` diz o motivo, o endereço e os shaders que estavam sendo feitos ([video/fault.h](video/fault.h)). Nos três quadros seguintes cada desenho vai sozinho: se um deles parar a placa outra vez, é ele, e não é mais feito. Os shaders também não leem nem gravam além do fim de um bloco de dados, que era uma das causas possíveis ([shaders/bounds.h](shaders/bounds.h)).

O `.exe` e o `.nro` contêm o programa traduzido: também não publique.

### Filmes

Quem lê e decodifica os filmes é o FFmpeg ([boot/film.c](boot/film.c)): no Switch, com o decodificador de vídeo do console. Cada quadro aparece na sua hora, e os que atrasam são pulados. O som do próprio filme toca só se o programa não tocar outro ao mesmo tempo. O teste cria um filme com o número de cada quadro escrito nele, e precisa do FFmpeg do MSYS2 (`mingw-w64-clang-x86_64-ffmpeg`); sem ele, é pulado.

```sh
bash tests/film/build.sh
```

### Programa de teste no Switch

Precisa do devkitPro com devkitA64, libnx, deko3d e uam (grupo `switch-dev`), do pacote `switch-ffmpeg`, e do que os testes do tradutor e dos shaders precisam. Se ele não estiver em `C:\devkitPro`, indique a pasta em `DEVKITPRO_DIR`.

```sh
bash switch/build.sh    # gera out/switch/victory-nx.nro
```

Copie o `.nro` para a pasta `switch` do cartão SD. Pelo Álbum a memória é reduzida. Para as condições que o port vai usar, crie no Sphaira um atalho (forwarder) do `.nro` com endereços de 39 bits e 4 núcleos; abrir o hbmenu segurando R ao iniciar um jogo também dá a memória completa, mas os endereços e os núcleos dependem do jogo. O resultado aparece na tela e fica em `switch/victory-nx/resultado.txt` no cartão. Se o tradutor der alguma diferença, os detalhes ficam em `tradutor.txt`, na mesma pasta. O custo das barreiras fica em `medidas.txt`.

### Versão de referência no PC

Só para Windows por enquanto. Instale o [MSYS2](https://www.msys2.org/) com os pacotes listados em `external/ps4_core/port/packaging/windows/README.md`, mais `mingw-w64-clang-x86_64-freetype`, e indique a pasta em `MSYS2_ROOT`:

```sh
export MSYS2_ROOT=/c/msys64
bash pc/build.sh        # compila o PS4 Core com as funções deste projeto
bash pc/test_core.sh    # testes do PS4 Core; não usa arquivos do jogo, mas precisa de Vulkan
```

## Créditos e licença

GPL-2.0-or-later ([LICENSE](LICENSE)). Este projeto se apoia no trabalho de KaueSantosOFC (OlympusPort), HayatoG (ps4_core e gr2_pc), FelipePrado0 (SpartanPort), deadinside28 e Supermedo (bloodborne_pc), danfromtico (mesa-switch) e do shadPS4 Emulator Project. A lista completa está em [docs/CREDITOS.md](docs/CREDITOS.md).

J-Stars Victory VS+, PlayStation e Nintendo Switch são marcas dos respectivos donos, que não participam deste projeto nem o apoiam.
