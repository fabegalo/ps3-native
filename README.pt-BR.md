<div align="center">
  <img src="docs/assets/ps3-native-banner.png" alt="Arte conceitual do ps3-native; não é uma captura de jogo" width="100%" />

# ps3-native

**Execute software original do PlayStation 3 com recompilação nativa antecipada.**

[![CI](https://img.shields.io/github/actions/workflow/status/fabegalo/ps3-native/ci.yml?branch=main&label=CI)](https://github.com/fabegalo/ps3-native/actions/workflows/ci.yml)
[![Evidência: Windows x64](https://img.shields.io/badge/evidence-Windows%20x64-107c10)](#estado-atual)
[![Experimental](https://img.shields.io/badge/status-experimental-orange)](#estado-atual)
[![Licença](https://img.shields.io/badge/license-BSD--3--Clause-blue)](LICENSE)

[English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Download](#download-e-instalação) · [Compilação](#compilar-e-verificar) · [Uso](#contratos-dos-comandos)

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
| **God of War** | God of War I: menus originais, seleção de dificuldade, cinemática de abertura MPEG-2 decodificada por SPU AOT e gameplay controlável na primeira fase (ataques, movimento, combate, o vídeo tutorial do jogo com áudio multicanal) no perfil RSX normal, com MSAA nativo de duas amostras e downmix multicanal Type A | Taxa de quadros (~4,5 FPS na gameplay da primeira fase, 1% low 2,4 FPS). Seletor: estatísticas ZCULL desconhecidas |
| **God of War: Ascension** | Sessão de desenvolvimento com PAF original e controle virtual chegou à prisão e ao inventário com sincronização RSX/SPURS normal | Defeitos graves de imagem, baixa taxa de quadros e controle do personagem sem comprovação |
| **El Chavo** | Intro original, seis workers SPU, jobs AOT por DMA e criação do registro original na flash virtual | Inicialização do PAF chega à consulta PS Code do AIM; indicador original de save, menu e gameplay |
| **VSH/XMB original** | Execução parcial do firmware original por AOT | Boot completo, navegação e retorno entre sistema e jogo |
| **Runtime e plataformas** | Windows x64, GPU real com D3D12 e regressões locais em Release; Linux x64 (Ubuntu 26.04 no WSL, Clang 21) compila, passa sua suíte CTest e executa a fixture do runner de produção | Evidência de jogos no Linux; execução em macOS, ARM64 e Steam Deck; backends nativos de SAVE e troféus fora do Windows |

Os resultados valem para a revisão e os módulos preparados que foram testados. Não certificam o jogo inteiro. O controle físico e a saída audível não foram revalidados nesta sessão.

A revisão upstream está fixada em [`e85647a`](deps.lock.json), com [patches versionados](patches/ps3recomp) verificados por hash. O CI compila Windows, Linux e macOS; uma compilação aprovada é uma evidência diferente de gameplay.

## Download e instalação

Os pacotes são publicados no [GitHub Releases](https://github.com/fabegalo/ps3-native/releases).
A `v0.1.0-preview.1` é uma **pré-release de prévia**: espere recursos ausentes, falhas e desempenho baixo.
Não é preciso clonar o repositório, usar IDE nem saber programar.

| Pacote | Situação na v0.1.0-preview.1 |
| --- | --- |
| `ps3-native-<versão>-windows-x64.zip` | Publicado. Compilado e testado pelo CI. Launcher, preparação e sessões foram validados com software original a partir do pacote extraído, no PC do mantenedor ([validado com este pacote](#validado-com-este-pacote)) |
| `ps3-native-<versão>-windows-arm64.zip` | Candidato do CI, **não publicado**: nunca foi executado em hardware ARM64 |
| `…-linux-x64.tar.gz`, `…-linux-arm64.tar.gz`, `…-macos-x64.zip`, `…-macos-arm64.zip` | Candidatos do CI, **não publicados**: o renderizador D3D12 e os backends de saves e troféus só foram validados no Windows |

Um pacote só é gerado a partir da tag de versão depois que passam no CI a compilação Release,
todos os testes, a verificação do conteúdo do pacote e um teste de instalação limpa. Nesse
teste, as ferramentas do pacote traduzem, compilam, vinculam e executam a fixture PPU/SPU do
próprio projeto. A página da release mostra o SHA-256 de cada arquivo ao lado dele, e o
`package-manifest.json` dentro do pacote registra versão, plataforma, commit de origem e arquivos.

1. Baixe o zip do Windows e confira no PowerShell:
   `(Get-FileHash .\ps3-native-0.1.0-preview.1-windows-x64.zip -Algorithm SHA256).Hash`
   deve ser igual ao SHA-256 que a página da release mostra ao lado do arquivo.
2. Extraia para um caminho curto seu, por exemplo `C:\Games\ps3-native`. A pasta do pacote só é
   lida. Seus dados ficam em `%LOCALAPPDATA%\ps3-native` (ou em `PS3_NATIVE_DATA_DIR`), então
   uma versão nova pode substituir a pasta do pacote a qualquer momento.
3. Execute `ps3-native.exe`. Os binários não têm assinatura de código, então o SmartScreen do
   Windows pode pedir confirmação (*Mais informações → Executar assim mesmo*). O `ps3n.exe` oferece as mesmas funções pela linha de comando.

### Requisitos

- Windows 10 ou 11 x64, GPU com Direct3D 12 e um dispositivo de saída de áudio.
- Para **preparar** um título (uma vez por revisão): o
  [Microsoft C++ Build Tools](https://visualstudio.microsoft.com/visual-cpp-build-tools/) 2022
  ou mais recente, gratuito, com *Desenvolvimento para desktop com C++* e *Ferramentas Clang do
  C++ para Windows*. Os headers e bibliotecas da Microsoft não podem ser redistribuídos. Python,
  CMake e Ninja vêm no pacote. A página **Diagnóstico** mostra o que foi encontrado e o que falta.
- Disco: cerca de 140 MB para o pacote, mais **pelo menos 20 GiB livres** para uma preparação.
  A primeira preparação de um título traduz e compila tudo; num PC com 16 threads levou de 20 a 25
  minutos por título. Depois disso, os dois títulos preparados ocupavam 1,2 GB na pasta de dados.

### Firmware e módulos descriptografados

O ps3-native executa somente o seu próprio software original. Ele **não** descriptografa, não
assina, não modifica e não contorna nenhuma proteção, e não contém chaves.

- **Firmware:** o `PS3UPDAT.PUP` 4.93 oficial. Adicione na página **Firmware**. Ele é
  identificado por SHA-256 e nunca é executado.
- **Jogo:** a pasta do disco ou do HDD (`PS3_GAME/` com `PARAM.SFO` e `USRDIR/`) da sua cópia.
  Ela é identificada pelo SHA-256 do SELF de boot original, então outras revisões são recusadas.
- **Módulos descriptografados:** o perfil de cada título lista os módulos exatos que ele precisa,
  por nome de arquivo e SHA-256. São o executável do jogo como ELF (por exemplo `EBOOT.elf` ou
  `GOW1.elf`) e os módulos SPRX do firmware como PRX ELF (`libsre.prx`, `sys_audio.prx`…), além de
  alguns originais criptografados usados só como identidade (`sys_audio.sprx`). Gere esses
  arquivos você mesmo, a partir do seu console e dos seus jogos, e coloque todos numa pasta da
  sua escolha. O nome dos arquivos não importa, só o conteúdo. Quando falta algo, o launcher
  lista os nomes e os hashes.

### Primeiros passos

1. Na página **Firmware**, adicione o `PS3UPDAT.PUP`.
2. Em **Importar**, adicione a pasta do jogo. Um título com perfil verificado aparece como *pronto
   para preparar*; qualquer outro aparece como *não suportado* e não é preparado.
3. Nos detalhes do jogo, escolha a pasta dos módulos descriptografados e clique em **Preparar**.
   As etapas são: verificação do original, identificação dos módulos, AOT PPU, AOT dos módulos do
   firmware, AOT SPU, configuração, compilação nativa e vinculação. O progresso aparece na tela,
   o trabalho pode ser cancelado e as etapas sem mudança são reaproveitadas.
4. Em **Controles**, escolha a vibração do controle e o magnetômetro (ligado ou desligado). O
   runtime nunca inventa essas configurações do console, então a primeira sessão espera essa escolha.
5. Conecte um controle XInput por USB e clique em **Jogar**. Os jogos preparados são builds
   estritas: o teclado **não** funciona como controle, e o controle é identificado pelo fabricante,
   produto e porta USB.

### Validado com este pacote

Testado em 10/12/2026 no Windows 11 x64 (16 threads, NVIDIA RTX 4070): o zip para Windows x64 foi
extraído fora da árvore de código-fonte e usado com uma pasta de dados própria, vazia.

| Título | Revisão | Resultado |
| --- | --- | --- |
| Angry Birds Trilogy | BLUS31054 01.00 | Primeira preparação: 25 minutos. Boot, logos, tela inicial e menus; vídeo de introdução; Classic 1-1 concluída (28.220 pontos; duas tentativas anteriores falharam pelas regras do próprio jogo); Classic 1-2 carregada; depois de reiniciar, o save ofereceu *Continue Classic 1-2*; 2 de 51 troféus offline desbloqueados |
| God of War I (God of War Collection) | BCUS98229 01.00 | Primeira preparação: 19 minutos (a etapa PPU foi reaproveitada de uma tentativa anterior). Menus, escolha de dificuldade, cinemática de abertura em MPEG-2, combate controlável na primeira fase (ataques, movimento, morte e reinício no checkpoint), superfícies MSAA 2× nativas, áudio estéreo vindo do sys_audio original. **Cerca de 3 FPS** em combate (mediana de amostras de um segundo durante 90 s; mínimas de 1 FPS) |

- Compilador: clang-cl do LLVM 22.1.8 no `PATH`, com o MSVC e o Windows SDK do Build Tools 2022.
  O Clang que o instalador do Build Tools inclui não foi testado nesta versão.
- A entrada veio do controle virtual do runtime, e as capturas, da leitura do backbuffer feita pelo
  próprio runtime. Nenhum controle físico foi testado. O áudio foi conferido no log da sessão (o
  sys_audio original entregou PCM diferente de zero à saída do PC), não de ouvido.
- Nesta execução o God of War I escolheu saída estéreo sem downmixer, então a conversão multicanal
  Type A foi coberta só pelo teste unitário.
- Este pacote não testou God of War: Ascension, El Chavo, God of War II nem o seletor da coleção.

### Gráficos, áudio e desempenho

- O RSX roda por Direct3D 12 no perfil normal. Superfícies NV47 de duas amostras viram MSAA 2×
  nativo, com ZCULL. Ainda não há escala de resolução nem tela cheia. Em *Gráficos* você liga ou
  desliga o vsync.
- Áudio: saída estéreo. Quando o jogo escolhe o downmixer Type A, os canais extras são convertidos
  para estéreo com a fórmula do sys_audio 4.93. Em *Áudio* você define o buffer do host (10–500 ms).
- Medido no PC do mantenedor (16 threads, NVIDIA RTX 4070). Angry Birds Trilogy é interativo.
  **God of War I roda entre 3 e 4,5 FPS na gameplay da primeira fase**, muito abaixo dos 30 FPS
  originais: 4,5 FPS de média (1% low 2,4) numa medição com tempo de quadro em desenvolvimento, e
  mediana de 3 FPS pelo contador da janela com o pacote da versão.

### Saves e troféus

Os saves ficam com o serviço de save nativo em `state/dev_hdd0/.native-savedata/<usuário>`, dentro
da pasta de dados. Eles pertencem ao usuário local e não estão no formato do console (sem PARAM.SFO
nem PFD), por isso não podem ser copiados para um PS3. Em *Saves* você lista, exporta (zip) e
importa saves; ao importar, o save substituído fica
guardado em `state/save-backups`. Os troféus são **somente locais e offline**: não existe conexão
com a PSN, e *Troféus* mostra o progresso de cada título. Atualizar o ps3-native nunca mexe na
pasta de dados.

### Limitações conhecidas

- Somente Windows x64. Duas revisões têm perfis com gameplay. A versão de desenvolvimento também inclui um perfil de diagnóstico para BCUS98232 01.00.
- O boot do VSH/XMB original está **incompleto**. O launcher é um gerenciador para PC, não um XMB.
- God of War I está longe da velocidade normal. O seletor do God of War Collection e o God of War II não são suportados.
- Ascension requer o ELF correspondente do VSH e a árvore original de `dev_flash` na pasta de módulos. Para escolher a classe virtual offline, use `settings set appliance_profile cex-br-13-6` ou passe `--appliance-profile cex-br-13-6` a `play`. Para desfazer a escolha, use `settings set appliance_profile off`. O gameplay segue sem comprovação. El Chavo ainda não tem perfil.
- Sem tela cheia. A entrada é um controle XInput por USB; não há entrada por teclado nos jogos preparados, e
  controles físicos não foram revalidados nesta versão (a validação usou o controle virtual do runtime).
- Binários sem assinatura. A verificação de atualização só avisa; baixe e substitua a pasta você mesmo.

### Solução de problemas

| Sintoma | O que fazer |
| --- | --- |
| *Não suportado* depois de importar | Só as revisões em [validado com este pacote](#validado-com-este-pacote) têm perfil |
| Uma lista de módulos faltando | Coloque os módulos descriptografados listados (com o SHA-256 correspondente) na sua pasta de módulos e prepare de novo |
| *This profile was verified with another PS3UPDAT.PUP* | Use o `PS3UPDAT.PUP` 4.93 oficial |
| *CMake / clang-cl / MSVC* não encontrado no Diagnóstico | Instale o Build Tools com o componente Clang e verifique de novo |
| *Configuring/Compiling the native module failed* | Abra o `configure.log` ou `compile.log` indicado na mensagem (pasta de dados, `builds/`). Use caminhos curtos e deixe 20 GiB livres |
| Taxa de quadros muito baixa | Esperado para o God of War I nesta prévia; feche outros programas pesados de GPU ou CPU |
| O antivírus remove o `ps3-native-module.exe` | Ele é compilado no seu PC, em `builds\` dentro da pasta de dados; libere essa pasta |

Os logs das sessões ficam na pasta `session/` dentro da pasta de dados. Eles derivam dos seus jogos; não os publique.

### Licenças e atribuições

O código próprio e o launcher são BSD-3-Clause ([LICENSE](LICENSE)). O ps3recomp é MIT, de Ned
Heller / sp00nznet. O decodificador ATRAC3plus dele é LGPL-2.1, vai como código-fonte e é
compilado no seu computador, então sempre pode ser revinculado. O Qt 6.8 é LGPL-3.0, vinculado
dinamicamente, com as fontes listadas em `licenses/Qt/SOURCES.txt`. Também vêm no pacote Python
(PSF), CMake (BSD-3-Clause), Ninja (Apache-2.0) e o runtime C++ da Microsoft. Veja
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Nenhum jogo, firmware, chave, módulo, save ou
tradução AOT é distribuído. PlayStation é marca registrada da Sony Interactive Entertainment;
este projeto não tem vínculo com a Sony.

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

Em checkouts existentes, execute `git submodule update --init`. O CMake verifica a revisão da dependência e aplica os patches fixados. Adicione `-DPS3_NATIVE_LAUNCHER=ON -DCMAKE_PREFIX_PATH=<prefixo do Qt 6.8>` para compilar o launcher Qt; o `scripts/package.py` monta um pacote e o `tests/package_smoke.py` o testa como instalação limpa.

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
