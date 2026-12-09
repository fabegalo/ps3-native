<div align="center">

# ps3-native

**Execute software original do PlayStation 3 com recompilação nativa antecipada.**

[![CI](https://img.shields.io/github/actions/workflow/status/fabegalo/ps3-native/ci.yml?branch=main&label=CI)](https://github.com/fabegalo/ps3-native/actions/workflows/ci.yml)
[![Evidência: Windows x64](https://img.shields.io/badge/evidence-Windows%20x64-107c10)](#estado-atual)
[![Experimental](https://img.shields.io/badge/status-experimental-orange)](#estado-atual)
[![Licença](https://img.shields.io/badge/license-BSD--3--Clause-blue)](LICENSE)

[English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Compilação](#compilar-e-verificar) · [Uso](#contratos-dos-comandos)

</div>

> **Experimental, com gameplay demonstrado localmente.** Angry Birds Trilogy concluiu a fase Classic 1-1 e carregou a 1-2. A compatibilidade com outros jogos e o boot completo do VSH/XMB original continuam em desenvolvimento.

## Veja funcionando

![Angry Birds Trilogy no ps3-native: Classic 1-1 concluída com 29.850 pontos na tela original LEVEL CLEARED](docs/assets/angry-birds-trilogy-level-cleared.png)

<sub>Captura real da GPU em teste local: Windows x64, NVIDIA RTX 4070, RSX/D3D12. Angry Birds Trilogy BLUS31054 01.00: mira, lançamentos, colisões, pontuação e tela original de conclusão da fase, usando controle virtual. As imagens do jogo pertencem aos respectivos titulares.</sub>

## O que é o ps3-native?

O ps3-native traduz o **código PPU/SPU antecipadamente (AOT)** e executa módulos nativos compilados com o runtime de compatibilidade, os serviços LV2/HLE e os gráficos RSX do [ps3recomp](https://github.com/sp00nznet/ps3recomp), de **Ned Heller / sp00nznet**. A execução guest não usa fallback para JIT ou interpretador de instruções.

O projeto segue as sete fronteiras compartilhadas de [x360-native](https://github.com/fabegalo/x360-native), [ps2-native](https://github.com/fabegalo/ps2-native) e [xone-native](https://github.com/fabegalo/xone-native). O ciclo original **VSH/XMB → jogo → VSH/XMB** continua sendo o objetivo; o launcher de gerenciamento cuida do conteúdo e da preparação.

## Estado atual

| Alvo | Demonstrado localmente | Ainda pendente |
| --- | --- | --- |
| **Angry Birds Trilogy** | Tela inicial/menu, Classic 1-1 concluída com **29.850 pontos**, gravação de saves, progresso offline de troféus e carregamento da Classic 1-2 | Campanha completa, compatibilidade ampla e validação da fidelidade do áudio |
| **God of War** | God of War I: menus originais, seleção de dificuldade, cinemática de abertura MPEG-2 decodificada por SPU AOT e gameplay controlável na primeira fase (ataques, movimento, combate, o vídeo tutorial do jogo com áudio multicanal) até o limite de 600 segundos de um ensaio isolado de MSAA nativo | Downmix Type A de áudio multicanal (fold original não roteado); calibração das amostras RSX no perfil normal. Seletor: estatísticas ZCULL desconhecidas |
| **God of War: Ascension** | Configuração original, serviço PAF/áudio, gravação/leitura de save, menus e carregamento de nova partida com controle/classe de aparelho virtuais; coordenação RSX/SPURS experimental | Sincronização no perfil normal; bloqueios AOT/RSX restantes e gameplay visível |
| **El Chavo** | Intro original, seis workers SPU, jobs AOT por DMA e criação do registro original na flash virtual | Inicialização do PAF chega à consulta PS Code do AIM; indicador original de save, menu e gameplay |
| **VSH/XMB original** | Execução parcial do firmware original por AOT | Boot completo, navegação e retorno entre sistema e jogo |
| **Runtime e plataformas** | Windows x64, GPU real com D3D12 e regressões locais em Release; Linux x64 (Ubuntu 26.04 no WSL, Clang 21) compila, passa sua suíte CTest e executa a fixture do runner de produção | Evidência de jogos no Linux; execução em macOS, ARM64 e Steam Deck; backends nativos de SAVE e troféus fora do Windows |

Os resultados valem para a revisão e os módulos preparados que foram testados. Não certificam o jogo inteiro. O controle físico e a saída audível não foram revalidados nesta sessão.

A revisão upstream está fixada em [`e85647a`](deps.lock.json), com [patches versionados](patches/ps3recomp) verificados por hash. O CI compila Windows, Linux e macOS; uma compilação aprovada é uma evidência diferente de gameplay.

## Compilar e verificar

Requisitos: **Git, CMake 3.25+, Ninja, Python 3.11+ e Clang/C++20**. Linux e macOS também precisam dos arquivos de desenvolvimento do SDL2. No Windows, use um prompt de desenvolvedor x64 com **clang-cl**, headers/bibliotecas do MSVC e Windows SDK.

```sh
git clone --recurse-submodules https://github.com/fabegalo/ps3-native.git
cd ps3-native
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
cmake --build build --parallel 3
ctest --test-dir build --output-on-failure
```

No Windows, substitua o comando de configuração por:

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang-cl -DCMAKE_CXX_COMPILER=clang-cl
```

Em checkouts existentes, execute `git submodule update --init`. O CMake verifica a revisão da dependência e aplica os patches fixados. O launcher funciona a partir da árvore de fontes; ainda não há uma distribuição pronta para o usuário final.

## Contratos dos comandos

Mantenha seu firmware e seus jogos localmente, por exemplo:

```text
firmware/PS3UPDAT.PUP
content/games/<titulo>/PS3_GAME/
```

As duas pastas são ignoradas pelo Git. Os originais também podem ficar em outro disco; a importação referencia os caminhos existentes sem copiar as árvores dos jogos.

```sh
python src/ps3native/cli.py inspect "content/games/<titulo>/PS3_GAME"
python src/ps3native/cli.py import "firmware/PS3UPDAT.PUP"
python src/ps3native/cli.py prepare --help
python src/ps3native/cli.py run --help
```

`inspect` inventaria o conteúdo; `import` o registra no catálogo local. `prepare` gera artefatos AOT, e `run` exige um módulo nativo compilado vinculado aos hashes exatos da entrada. Os jogos também precisam das dependências originais de firmware preparadas localmente. Importar um jogo ou gerar código não basta para executá-lo; operações sem suporte param explicitamente. O comando `system` ainda não inicia uma XMB completa.

Ao vincular um módulo nativo, `prepare --bind-native --dev-flash <pasta-do-firmware-extraído>` também vincula os arquivos do firmware por hash e os monta somente para leitura em `/dev_flash`.

`run --appliance-profile cex-br-13-6` fornece explicitamente uma classe PS Code virtual offline aos clientes originais do sistema. É uma configuração declarada do dispositivo, não uma identidade de console físico; IDPS, OpenPSID e autenticação continuam sem suporte.

## Contribuição e licença

Consulte [AGENTS.md](AGENTS.md) para as regras de arquitetura e validação. Corrija componentes compartilhados com regressões reutilizáveis, preserve originais e saves locais e diferencie fixtures, testes de GPU, boot original e gameplay.

Código próprio: [BSD-3-Clause](LICENSE). ps3recomp: MIT e licenças das dependências, incluindo seu decodificador ATRAC padrão LGPL-2.1; veja os [avisos de terceiros](THIRD_PARTY_NOTICES.md). O [RPCS3](https://github.com/RPCS3/rpcs3) é uma referência técnica; sua implementação GPL não é copiada para este projeto. Não são distribuídos jogos, firmware, chaves, SDKs proprietários ou código proprietário gerado.
