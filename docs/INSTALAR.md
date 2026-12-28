# Como instalar o Victory-Nx

O jogo não vem junto, e nem pode: cada pessoa monta a própria versão, no próprio computador, com os arquivos do jogo que comprou. O que sai da montagem tem partes do jogo dentro. **É só para o seu console: não publique nem envie a ninguém.** Não peça nem ofereça arquivos do jogo aqui.

## O que é preciso

- **Um Nintendo Switch desbloqueado**, com Atmosphère e o [Sphaira](https://github.com/ITotalJustice/sphaira). O teste foi feito no firmware 22.5.0; no 23 ainda não.
- **O seu J-Stars Victory VS+ de PS4** (CUSA01593) **com o update 1.02**, copiado do seu próprio PS4 e já decifrado, em pasta. Dentro dela têm que estar `eboot.bin`, `sce_module` e `data`. Arquivos `.pkg` não são lidos.
- **Um PC com Windows** e uns 5 GB livres. No Linux o montador deve funcionar, mas nunca foi testado.
- **Uns 4 GB livres no cartão SD.**

## 1. Preparar o computador (só na primeira vez)

1. Instale o [Python](https://www.python.org/downloads/) 3.12 ou mais novo. No instalador, marque "Add python.exe to PATH".
2. Instale o [devkitPro](https://github.com/devkitPro/installer/releases) e marque "Switch Development". Deixe a pasta como está, `C:\devkitPro`.
3. Baixe o Victory-Nx: na página do projeto, "Code" e "Download ZIP", e extraia numa pasta de caminho curto, como `C:\Victory-Nx`.

O resto o próprio montador baixa, depois de mostrar o que é e perguntar.

## 2. Montar

Abra o `montar.bat` e arraste a pasta do jogo para a janela quando ele pedir. Se o update estiver em outra pasta, indique-a em seguida.

O montador:

1. confere as ferramentas e baixa as que faltam;
2. confere se o jogo é a versão testada e se não falta nenhum arquivo;
3. traduz o programa do jogo e o compila para o Switch, o que leva alguns minutos (na primeira vez, uns 7 num PC de 12 núcleos, e mais num menor);
4. deixa tudo pronto em `out\cartao`.

Seus arquivos do jogo só são lidos, nunca mudados. Rodar de novo, com uma versão nova do Victory-Nx, refaz só o que mudou.

Pelo terminal dá para fazer tudo de uma vez, e até gravar direto no cartão (aqui, `F:`):

```powershell
python montar.py "D:\Jogos\CUSA01593" "D:\Jogos\CUSA01593-update" --cartao F:/
```

## 3. Pôr no cartão

Copie a pasta `switch`, de dentro de `out\cartao`, para a raiz do cartão SD. Fica assim:

```
switch/victory-nx/jogo.nro
switch/victory-nx/jogo/data/PS4/...
```

## 4. Abrir

1. No Sphaira, crie um atalho (forwarder) do `jogo.nro`, com **endereços de 39 bits** e **4 núcleos**, e abra o jogo por ele. Pelo Álbum o console dá pouca memória aos programas, e o jogo pode não abrir.
2. Enquanto o jogo carrega, aparece uma tela com o ícone do Victory-Nx.
3. **Na primeira luta em cada cenário a tela pode ficar preta por uns 25 segundos, ou mais.** Não feche o jogo: o console está preparando os shaders. Há também umas travadas quando um golpe ou personagem aparece pela primeira vez. O que foi preparado fica guardado no cartão, e da próxima vez é bem mais rápido.

## No jogo

| Botões | O que fazem |
|---|---|
| Segurar − e apertar o analógico direito | Menu do Victory-Nx: resolução, filtros, quadros gerados e idioma |
| + e − juntos | Sair |
| − com o analógico esquerdo apertado | Foto, com informações para achar defeitos |

As escolhas ficam em `switch/victory-nx/opcoes.txt`, e o progresso, em `switch/victory-nx/dados`. **Faça uma cópia da pasta `dados` antes de atualizar.**

### Quadros gerados (opcional)

A opção põe um quadro calculado entre cada dois do jogo, e a tela passa de 30 para 60 por segundo. Precisa de um arquivo feito com a `Lossless.dll` (3.2.2 ou 3.3) da **sua** cópia do [Lossless Scaling](https://store.steampowered.com/app/993090/Lossless_Scaling/):

```powershell
python montar.py "PASTA_DO_JOGO" --lossless "C:\Program Files (x86)\Steam\steamapps\common\Lossless Scaling\Lossless.dll"
```

Não passe adiante nem a DLL nem o `limitlessnx-network.pack` que sai dela.

## Se algo der errado

| O que aparece | O que fazer |
|---|---|
| "arquivo SELF cifrado" | O dump ainda está cifrado. É preciso o já decifrado, feito no seu PS4 |
| "Não dá para conferir a versão daqui" | É só um aviso: o montador não traz dados do jogo para comparar. Veja se o seu é o CUSA01593 com o update 1.02 |
| "Faltam arquivos do jogo" com `partition_op_patch_ps4.cpk` | Falta indicar a pasta do update 1.02 |
| "Não achei o devkitPro" | Instale-o, ou diga a pasta dele na variável `DEVKITPRO_DIR` |
| "A compilação falhou" | O motivo está em `out\montagem.txt` |
| A tela do ícone não sai, passado meio minuto | Aperte os dois analógicos juntos: aparece o que o programa está fazendo |
| O jogo fecha ou para no console | O motivo está em `switch/victory-nx/jogo.txt`, no cartão |

Para avisar de um defeito, abra uma "issue" e junte o `jogo.txt` (ou o `montagem.txt`) e o que você estava fazendo. O `montagem.txt` mostra o nome das suas pastas: apague o que não quiser mostrar. **Não junte arquivos do jogo, nem o `jogo.nro`, nem as pastas `jogo` e `shaders`.**
