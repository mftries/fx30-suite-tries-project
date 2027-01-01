# TRIES PROJECT — FX30 Suite (Sony ILME-FX30, firmware 6.01)

[![Release](https://img.shields.io/github/v/release/mftries/fx30-suite-tries-project?style=flat-square&color=f59e0b)](https://github.com/mftries/fx30-suite-tries-project/releases/latest)

**[Português](#português) · [English](#english) · [Novidades / Changelog](CHANGELOG.md)**

![Menu da v1.3.18 / v1.3.18 menu](docs/menu.png)

---

# Português

Open Gate 3:2, gravação em SSD USB-C, backup do cartão e outras funções para a Sony FX30, num menu que abre na própria câmera. Instala pelo Windows ou pelo Mac e pode ser desinstalado.

> **Só para a FX30 com firmware 6.01.** Software experimental e não oficial, sem ligação com a Sony. Você assume o risco.
>
> Parte da v1.3.18 ainda não foi confirmada na câmera. Veja [o que já foi testado](#o-que-já-foi-testado) antes de instalar. A [v1.3.5](https://github.com/mftries/fx30-suite-tries-project/releases/tag/v1.3.5) continua disponível.

## O que ela faz

Segure o **botão central (OK) por 1 segundo** para abrir o menu. Cima e baixo escolhem, os lados trocam de aba, OK ativa e MENU sai.

| Aba | Item | Para que serve |
|---|---|---|
| **IMAGEM** | Open Gate 3.8K | Grava o sensor inteiro em 3:2 (3840×2560) |
| | 5.7K XAVC S 4K | Grava 5760×3840 com a câmera em XAVC S 4K, 23.98p ou 25p |
| | RAW 4.7K | Experimental: um toque na lixeira grava um clipe CinemaDNG. Exige [preparar o SSD](#raw-47k-experimental) |
| | Playback 3:2 | Mostra os vídeos 3:2 na câmera |
| **QUALIDADE** | Full HD do 6K | 1080p em 60p e 50p a partir da leitura 6K do sensor |
| | Redução de ruído | Desligada, deixa mais detalhe e mais grão |
| | 4K 200/300 Mbps | Aumenta a taxa do XAVC S e do XAVC HS em 24/25/30p |
| **SSD** | Gravar no SSD | Grava no SSD USB-C pelo Slot 2 |
| | Backup do cartão | Copia os vídeos e as fotos do Slot 1 para o SSD |
| | Auto ao plugar SSD | Pergunta o que fazer quando o SSD é conectado |
| **SISTEMA** | Atualizar tela, Idioma, DOOM, Limpar NVRAM/5.7K, Fechar | |

Com o Open Gate ou o 5.7K ligados, entram junto a correção da área de foco em 3:2, a correção de pixels quentes e a saída HDMI em 3:2.

Os ajustes de imagem ficam só na RAM. A câmera lembra se o Open Gate 3.8K estava ligado e o aplica de novo ao iniciar; o 5.7K e a aba QUALIDADE voltam ao normal quando a câmera reinicia.

### Atalhos

| Botão | Ação |
|---|---|
| OK, 1 s | Abre o menu |
| C5 (lupa de foco), 1,2 s | Liga e desliga o Open Gate 3.8K |
| Lixeira, 1,5 s | Liga e desliga a gravação no SSD |
| Lixeira, toque curto | Grava um clipe RAW, se o RAW 4.7K estiver ligado |

## Instalar ou atualizar

Na câmera: bateria acima de 70%, Bluetooth ligado e **MENU → Configuração → USB → Modo de conexão USB → Armazenamento em massa (MSC)**.

**Windows**
1. Baixe o `FX30_Suite_v1.3.18.exe` em [Releases](https://github.com/mftries/fx30-suite-tries-project/releases/latest).
2. Conecte a FX30 pela USB-C e abra o programa.
3. Na primeira vez, clique em **Instalar Driver USB (Zadig)** e instale o `libusb-win32` para a `ILME-FX30`. Repita para o `Sony USB Device` quando ele aparecer.
4. Clique em **1. Pré-voo / Atualizar Suíte** e espere `PREFLIGHT_ALL_PASS`. Se aparecer `FAIL`, pare.
5. Primeira instalação: clique em **2. Instalar Suíte Permanente**. Quem já tem a suíte só precisa do passo 4.
6. Desconecte o cabo e reinicie a câmera.

Para voltar a ver o cartão da câmera no Windows, use **Restaurar USB (SD)**.

**macOS**
1. Baixe o `FX30_Suite_macOS_v1.3.18.dmg` e arraste o **FX30 Suite** para **Aplicativos**.
2. Na primeira vez, clique com o botão direito e escolha **Abrir**.
3. Siga os passos 4 a 6 acima. O Mac pede a senha de administrador e não precisa do Zadig.

Não tire o cabo nem a bateria durante a instalação.

## Como usar

### Gravar no SSD
O SSD precisa estar em **exFAT**.
1. Deixe o **Slot 2 vazio**.
2. Ligue **SSD → Gravar no SSD**, ou segure a lixeira por 1,5 s.
3. Conecte o SSD e espere o aviso com o tamanho dele.
4. Coloque um cartão SD qualquer no Slot 2. Ele só avisa a câmera que há mídia ali; a gravação vai para o SSD.
5. Escolha o Slot 2 como mídia de gravação e grave.

Pare a gravação antes de tirar o SSD.

### Backup do cartão
1. Com o cartão no Slot 1, conecte o SSD em exFAT. Ative antes **Auto ao plugar SSD** para a câmera perguntar sozinha, ou abra **SSD → Backup do cartão**.
2. A tela mostra porcentagem, velocidade, tempo restante e arquivo atual. Segure MENU para cancelar.
3. A cópia fica na pasta `FX30_BACKUP` do SSD. Arquivos que já estão lá com o mesmo tamanho são pulados.

O cartão só é lido. **A suíte não compara a cópia com o original:** confira os arquivos no computador antes de formatar o cartão.

### Open Gate 3.8K
Use um destes formatos:
- XAVC S-I 4K, 4:2:2 10 bits: 23.98p, 25p ou 29.97p
- XAVC S 4K, 4:2:2 10 bits ou 4:2:0 8 bits: 23.98p ou 25p
- XAVC HS 4K, 4:2:0 10 bits: 23.98p ou 25p. Evite o XAVC HS em 4:2:2 10 bits

### 5.7K
Ligue pelo menu e use **XAVC S 4K em 23.98p ou 25p**, com um cartão rápido ou SSD. O 3.8K é desligado antes, e para voltar a ele é preciso desligar o 5.7K.

### RAW 4.7K (experimental)
Cada quadro tem cerca de 24 MB, mais do que o SSD conseguiu receber em tempo real nos nossos testes. **Espere perda de quadros.**
1. No Windows, com o [Node.js](https://nodejs.org), reserve espaço no SSD em exFAT: `node windows/raw_pool.js prep E: 32`, trocando `E:` pela letra do SSD e `32` pelo tamanho em GB.
2. Na câmera, ligue o RAW 4.7K e toque na lixeira para gravar.
3. No computador, extraia os clipes: `node windows/raw_pool.js extract E:\FX3_RAW\RAW_POOL.FX3 C:\FX30_RAW_DNG`

### DOOM
1. Baixe o `FX30_DOOM_v1.3.18.zip` e copie o `DOOM.BIN` para a raiz de um cartão **exFAT** ou do SSD. Cartões de até 32 GB costumam vir em FAT32, que a suíte não lê.
2. Copie também o `DOOM1.WAD`, da versão shareware 1.9, que não vem no pacote. O SHA-1 dele é `5b2e249b9c5133ec987b3ea77596381dc0d6bc1d`. `DOOM.WAD` e `DOOM2.WAD` do seu próprio jogo também são procurados, mas não foram testados.
3. Abra **SISTEMA → DOOM**.

O `DOOM.BIN` precisa ser da mesma versão da suíte. O jogo não tem som e as partidas salvas somem ao desligar.

| Botão | No jogo | Botão | No jogo |
|---|---|---|---|
| Direcional | Andar e virar | C3 | Liga e desliga a corrida |
| C1 ou AF-ON | Atirar | C5 | Mapa |
| OK ou FN | Abrir porta | MENU | Menu do jogo |
| Zoom | Andar de lado | PLAY | Responder "sim" |
| C2 | Trocar de arma | Lixeira, 1 s | Sair |

## O que já foi testado

| Recurso | Na câmera | No computador |
|---|---|---|
| Open Gate 3.8K, 5.7K, playback 3:2 e SSD | Sim, em versões anteriores | Sim |
| Backup e pergunta ao plugar o SSD | Sim, na v1.3.8 | Sim |
| Instalador novo (pré-voo) | Sim, na v1.3.12 | Sim |
| Botões do menu separados da câmera | Sim, na v1.3.15 | Sim |
| Menu sem a tela da câmera por cima (v1.3.16) | **Ainda não** | Sim |
| DOOM | Abriu na v1.3.17 e fechou sozinho. **A correção da v1.3.18 ainda não foi confirmada** | Sim |
| Foco em 3:2, Full HD do 6K, redução de ruído, 200/300 Mbps | **Ainda não** | Sim |
| Pixels quentes e HDMI 3:2 | Só as conferências do pré-voo; o resultado na imagem **ainda não** | Sim |
| Aplicativo de Mac com a v1.3.18 | **Ainda não** | Sim, em simulação |

Se você testar algum desses itens, conte em [Issues](https://github.com/mftries/fx30-suite-tries-project/issues).

## Emergência e desinstalação

Crie um arquivo vazio com um destes nomes na raiz do cartão e ligue a câmera:

| Arquivo | Efeito |
|---|---|
| `FX30_SUITE.OFF` | A suíte não inicia |
| `FX30_OG.OFF` | Não liga o Open Gate |
| `FX30_FOCO.OFF` | Não aplica a correção de foco |
| `FX30_DDX.OFF` | Não aplica a correção de pixels quentes |
| `FX30_HDMI32.OFF` | Não aplica o HDMI 3:2 |

Para remover tudo, use **3. Desinstalar** no programa. Na memória permanente a suíte ocupa `/setting` e troca um arquivo de script de 503 bytes, `/usr/bin/startBTCore.sh`; a desinstalação devolve o script original. Os programas da Sony não são alterados no disco da câmera.

---

# English

Open Gate 3:2, USB-C SSD recording, card backup and more for the Sony FX30, from a menu that opens on the camera itself. It installs from Windows or macOS and can be uninstalled.

> **For the FX30 on firmware 6.01 only.** Unofficial, experimental software, not affiliated with Sony. Use it at your own risk.
>
> Parts of v1.3.18 have not been confirmed on a camera yet. Read [what has been tested](#what-has-been-tested) before installing. [v1.3.5](https://github.com/mftries/fx30-suite-tries-project/releases/tag/v1.3.5) is still available.

## What it does

Hold the **center button (OK) for 1 second** to open the menu. Up and down select, left and right change tabs, OK activates and MENU closes.

| Tab | Item | What it is for |
|---|---|---|
| **IMAGE** | Open Gate 3.8K | Records the full sensor in 3:2 (3840×2560) |
| | 5.7K XAVC S 4K | Records 5760×3840 with the camera set to XAVC S 4K, 23.98p or 25p |
| | RAW 4.7K | Experimental: a short press on Trash records a CinemaDNG clip. The [SSD must be prepared](#raw-47k-experimental-1) |
| | Playback 3:2 | Plays 3:2 clips on the camera |
| **QUALITY** | Full HD from 6K | 1080p at 60p and 50p from the 6K sensor readout |
| | Noise reduction | Turning it off keeps more detail and more grain |
| | 4K 200/300 Mbps | Raises the XAVC S and XAVC HS bitrate at 24/25/30p |
| **SSD** | Record to SSD | Records to the USB-C SSD through Slot 2 |
| | Card backup | Copies videos and photos from Slot 1 to the SSD |
| | Ask when SSD plugs | Asks what to do when the SSD is connected |
| **SYSTEM** | Refresh view, Language, DOOM, Clear NVRAM/5.7K, Close | |

With Open Gate or 5.7K on, three fixes are applied with it: the 3:2 focus area, hot pixels, and 3:2 HDMI output.

Image changes live in RAM only. The camera remembers whether Open Gate 3.8K was on and applies it again at startup; 5.7K and the QUALITY tab return to normal when the camera restarts.

### Shortcuts

| Button | Action |
|---|---|
| OK, 1 s | Opens the menu |
| C5 (focus magnifier), 1.2 s | Turns Open Gate 3.8K on and off |
| Trash, 1.5 s | Turns SSD recording on and off |
| Trash, short press | Records a RAW clip, if RAW 4.7K is on |

## Install or update

On the camera: battery above 70%, Bluetooth on, and **MENU → Setup → USB → USB Connection Mode → Mass Storage (MSC)**.

**Windows**
1. Download `FX30_Suite_v1.3.18.exe` from [Releases](https://github.com/mftries/fx30-suite-tries-project/releases/latest).
2. Connect the FX30 over USB-C and open the app.
3. The first time, click **Install USB Driver (Zadig)** and install `libusb-win32` for `ILME-FX30`. Do the same for `Sony USB Device` when it appears.
4. Click **1. Pre-flight / Update Suite** and wait for `PREFLIGHT_ALL_PASS`. If you see `FAIL`, stop.
5. First install: click **2. Install Permanent Suite**. If you already have the suite, step 4 is enough.
6. Unplug the cable and restart the camera.

To see the camera's card in Windows again, use **Restore USB (SD)**.

**macOS**
1. Download `FX30_Suite_macOS_v1.3.18.dmg` and drag **FX30 Suite** to **Applications**.
2. The first time, right-click it and choose **Open**.
3. Follow steps 4 to 6 above. macOS asks for the administrator password and does not need Zadig.

Do not remove the cable or the battery while installing.

## How to use it

### Record to the SSD
The SSD must be formatted as **exFAT**.
1. Leave **Slot 2 empty**.
2. Turn on **SSD → Record to SSD**, or hold Trash for 1.5 s.
3. Connect the SSD and wait for the message with its size.
4. Insert any SD card in Slot 2. It only tells the camera that media is present; recording goes to the SSD.
5. Set Slot 2 as the recording media and record.

Stop recording before unplugging the SSD.

### Card backup
1. With the card in Slot 1, connect the exFAT SSD. Turn on **Ask when SSD plugs** beforehand to be asked automatically, or open **SSD → Card backup**.
2. The screen shows percentage, speed, time left and the current file. Hold MENU to cancel.
3. Copies go to the `FX30_BACKUP` folder on the SSD. Files already there with the same size are skipped.

The card is only read. **The suite does not compare the copy with the original:** check the files on a computer before formatting the card.

### Open Gate 3.8K
Use one of these formats:
- XAVC S-I 4K, 4:2:2 10-bit: 23.98p, 25p or 29.97p
- XAVC S 4K, 4:2:2 10-bit or 4:2:0 8-bit: 23.98p or 25p
- XAVC HS 4K, 4:2:0 10-bit: 23.98p or 25p. Avoid XAVC HS 4:2:2 10-bit

### 5.7K
Turn it on in the menu and use **XAVC S 4K at 23.98p or 25p**, with a fast card or SSD. It turns 3.8K off first, and you must turn 5.7K off before going back to 3.8K.

### RAW 4.7K (experimental)
Each frame is about 24 MB, more than the SSD could take in real time in our tests. **Expect dropped frames.**
1. On Windows, with [Node.js](https://nodejs.org), reserve space on the exFAT SSD: `node windows/raw_pool.js prep E: 32`, replacing `E:` with the SSD's letter and `32` with the size in GB.
2. On the camera, turn on RAW 4.7K and press Trash to record.
3. On the computer, extract the clips: `node windows/raw_pool.js extract E:\FX3_RAW\RAW_POOL.FX3 C:\FX30_RAW_DNG`

### DOOM
1. Download `FX30_DOOM_v1.3.18.zip` and copy `DOOM.BIN` to the root of an **exFAT** card or the SSD. Cards up to 32 GB are usually FAT32, which the suite cannot read.
2. Also copy `DOOM1.WAD` from the 1.9 shareware release, which is not included. Its SHA-1 is `5b2e249b9c5133ec987b3ea77596381dc0d6bc1d`. The suite also looks for `DOOM.WAD` and `DOOM2.WAD` from your own copy of the game, but those are untested.
3. Open **SYSTEM → DOOM**.

`DOOM.BIN` must come from the same version as the suite. There is no sound, and saved games are lost at power-off.

| Button | In the game | Button | In the game |
|---|---|---|---|
| D-pad | Move and turn | C3 | Run on/off |
| C1 or AF-ON | Fire | C5 | Map |
| OK or FN | Open doors | MENU | Game menu |
| Zoom | Strafe | PLAY | Answer "yes" |
| C2 | Change weapon | Trash, 1 s | Quit |

## What has been tested

| Feature | On a camera | On a computer |
|---|---|---|
| Open Gate 3.8K, 5.7K, 3:2 playback and SSD | Yes, in earlier versions | Yes |
| Backup and the question when the SSD is plugged in | Yes, in v1.3.8 | Yes |
| New installer (pre-flight) | Yes, in v1.3.12 | Yes |
| Menu buttons kept away from the camera | Yes, in v1.3.15 | Yes |
| Menu without the camera screen drawing over it (v1.3.16) | **Not yet** | Yes |
| DOOM | Opened in v1.3.17 and closed by itself. **The v1.3.18 fix is not confirmed yet** | Yes |
| 3:2 focus, Full HD from 6K, noise reduction, 200/300 Mbps | **Not yet** | Yes |
| Hot pixels and 3:2 HDMI | Pre-flight checks only; the result in the image **not yet** | Yes |
| macOS app with v1.3.18 | **Not yet** | Yes, simulated |

If you try any of these, please report it in [Issues](https://github.com/mftries/fx30-suite-tries-project/issues).

## Emergency and uninstall

Create an empty file with one of these names in the root of the card and turn the camera on:

| File | Effect |
|---|---|
| `FX30_SUITE.OFF` | The suite does not start |
| `FX30_OG.OFF` | Open Gate stays off |
| `FX30_FOCO.OFF` | Skips the focus fix |
| `FX30_DDX.OFF` | Skips the hot pixel fix |
| `FX30_HDMI32.OFF` | Skips 3:2 HDMI |

To remove everything, use **3. Uninstall** in the app. In permanent storage the suite uses `/setting` and replaces one 503-byte script, `/usr/bin/startBTCore.sh`; uninstalling restores the original script. Sony's own programs are not changed in the camera's storage.

---

# Código, créditos e licença / Source, credits and license

- `daemon/`: programa da câmera e instaladores / camera program and installers
- `doom/`: motor do DOOM / DOOM engine
- `windows/`, `macos/`: aplicativos / apps

**Compilar / Build** (Node.js, Python 3, Zig 0.13.0):

```
cd daemon
node build_doom_fx30.js
node build_fx30_suite.js
```

Defina `ZIG` e `PYTHON` com o caminho de cada programa e coloque em `daemon/` o `startBTCore.sh.stock` da sua própria FX30 6.01. Arquivos da Sony não são distribuídos aqui. / Set `ZIG` and `PYTHON` to each program's path and put `startBTCore.sh.stock` from your own FX30 6.01 in `daemon/`. Sony files are not distributed here.

**Este projeto é baseado no trabalho de Arcane Lantern / This project is based on Arcane Lantern's work: https://github.com/ArcaneLantern — Copyright (C) 2026 Arcane Lantern**

- [ArcaneLantern/fx30-open-gate-test](https://github.com/ArcaneLantern/fx30-open-gate-test): Open Gate, 5.7K, playback 3:2. Contribuições de / contributions by **Maximapple** (pixels quentes / hot pixels, foco / focus, bitrate), **gudelgado1** (HDMI 3:2, Full HD 6K), **jeromykovatana** (XML 3:2, 5.7K volátil / volatile) e/and **Himpq** (foco / focus).
- [SonyHax/fx3-open-gate-research](https://github.com/SonyHax/fx3-open-gate-research): suíte permanente, SSD, RAW e port do DOOM / permanent suite, SSD, RAW and DOOM port.
- [Erlla/sony-a7m4-custom-firmware](https://github.com/Erlla/sony-a7m4-custom-firmware): pesquisa do SSD USB-C / USB-C SSD research.
- [nolan2628/ZVE10-Plugin](https://github.com/nolan2628/ZVE10-Plugin): ideia do menu na tela / on-screen menu idea.
- [ma1co/Sony-PMCA-RE](https://github.com/ma1co/Sony-PMCA-RE): comunicação USB / USB communication.
- [ozkl/doomgeneric](https://github.com/ozkl/doomgeneric): motor do DOOM / DOOM engine, © id Software, Simon Howard e outros / and others.
- [pbatard/libwdi](https://github.com/pbatard/libwdi): Zadig.

**Licença / License:** os módulos prontos da suíte usam partes GPL-3.0-only e por isso são distribuídos sob a **GPL-3.0-only**. O `DOOM.BIN` é **GPL-2.0-or-later**. O código próprio do TRIES PROJECT que não deriva de terceiros segue em **MIT**. Detalhes em [NOTICE](NOTICE). / The prebuilt suite modules contain GPL-3.0-only parts and are therefore distributed under **GPL-3.0-only**. `DOOM.BIN` is **GPL-2.0-or-later**. TRIES PROJECT's own code that is not derived from others remains **MIT**. Details in [NOTICE](NOTICE).
