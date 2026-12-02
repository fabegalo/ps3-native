<div align="center">

<img src="docs/assets/ps3-native-banner.png" alt="Arte conceitual do ps3-native com CELL, SPUs, RSX e execução nativa no PC; não é captura de jogo" width="100%" />

# ps3-native

**Projeto aberto de pesquisa para recompilação estática AOT de software do PlayStation 3, visando jogos originais e a VSH/XMB autêntica.**

[![CI](https://img.shields.io/github/actions/workflow/status/fabegalo/ps3-native/ci.yml?branch=main&label=CI)](https://github.com/fabegalo/ps3-native/actions/workflows/ci.yml)
[![Marco](https://img.shields.io/badge/milestone-M0%20%7C%20bootstrap-555)](#estado-atual)
[![Experimental](https://img.shields.io/badge/status-experimental-orange)](#estado-atual)
[![Licença](https://img.shields.io/badge/license-BSD--3--Clause-blue)](LICENSE)

[English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Compilação](#compilar-e-verificar) · [Comandos](#contratos-dos-comandos)

</div>

> **Pesquisa experimental com uma fase comercial concluída localmente.** O banner é uma arte conceitual. Angry Birds Trilogy Classic 1-1 chegou à tela original **LEVEL CLEARED** com **29.850 pontos**, controle virtual, física, saves e progresso nativo de troféus. Compatibilidade geral e boot da VSH/XMB original seguem sem verificação.

Baseado no [ps3recomp](https://github.com/sp00nznet/ps3recomp), de **Ned Heller / sp00nznet**, e na arquitetura compartilhada de [x360-native](https://github.com/fabegalo/x360-native), [ps2-native](https://github.com/fabegalo/ps2-native) e [xone-native](https://github.com/fabegalo/xone-native). A meta é preservar o ciclo autêntico **sistema → jogo → sistema**; o gerenciador não imita a XMB.

<a id="estado-atual"></a>

## Estado atual

| Área | Já demonstrado | Ainda não demonstrado |
| --- | --- | --- |
| PPU / SPU AOT | Programas sintéticos próprios compilados e executados; DMA SPU conferida | Execução genérica de jogos comerciais |
| Gráficos RSX | Regressão upstream D3D12 de pixels/profundidade validada em GPU local | Títulos jogáveis ou ampla cobertura RSX |
| Importação / preparação | Inventário somente leitura de jogos e PUP; geração AOT limitada de ELF PPU | Binding completo de módulos e execução nativa genérica |
| Firmware original | Entrada original do VSH 4.93 executada por AOT em diagnóstico local limitado | Boot VSH/XMB completo, navegação e retorno dos jogos |
| Plataformas | Windows x64 validado localmente; CI Windows, Linux e macOS configurada | Certificação de execução nos demais alvos |

## Compilar e verificar

Requisitos: Git, CMake 3.25+, Ninja, Python 3.11+ e Clang com suporte a C/C++20.
No Windows, use **clang-cl**, headers/bibliotecas MSVC e Windows SDK;
`cl.exe` não suporta os builtins usados pelo upstream. Reutilize ferramentas
instaladas. Linux e macOS precisam dos arquivos de desenvolvimento do SDL2.
A CI inicial inclui Windows, Linux e macOS; os alvos ARM continuam planejados.

```sh
git clone --recurse-submodules https://github.com/fabegalo/ps3-native.git
cd ps3-native
# Checkout existente: git submodule update --init
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
cmake --build build --parallel 3
ctest --test-dir build --output-on-failure
```

No Windows, em um prompt de desenvolvimento x64 com clang-cl, CMake e Ninja no PATH:

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang-cl -DCMAKE_CXX_COMPILER=clang-cl
cmake --build build --parallel 3
ctest --test-dir build --output-on-failure
.\build\ps3-native.exe --help
```

`scripts/devshell.cmd` inicializa o ambiente Visual Studio x64 já instalado;
não instala ferramentas nem altera o ambiente global. O launcher deste checkout
usa o Python e o código-fonte configurados pelo CMake. Ainda não é uma distribuição
portável para o usuário final. O M0 não cria ZIP ou Release.

## Contratos dos comandos

No POSIX, o launcher é `build/ps3-native`. O mesmo CLI também aceita:

```sh
python src/ps3native/cli.py inspect "/caminho/jogo/PS3_GAME"
python src/ps3native/cli.py --catalog .local/catalog import "/caminho/PS3UPDAT.PUP"
python src/ps3native/cli.py prepare "/caminho/legivel/EBOOT.elf"
python src/ps3native/cli.py prepare --fixture ppu
python src/ps3native/cli.py run --fixture ppu
python src/ps3native/cli.py prepare --fixture spu
python src/ps3native/cli.py run --fixture spu
python src/ps3native/cli.py system
```

Organização local sugerida: `content/games/<jogo>/PS3_GAME/` e
`firmware/PS3UPDAT.PUP`, ambos ignorados pelo Git. Os originais também podem
continuar em outro disco; importe o caminho existente sem movê-los ou duplicá-los.

| Comando | Comportamento efetivo no M0 |
| --- | --- |
| `inspect CAMINHO` | Inventário recursivo somente leitura: tamanhos, SHA-256, PARAM.SFO, tabela/versão textual do PUP e identificação ELF/SELF/PKG. Saída JSON. |
| `import CAMINHO` | Mesmo inventário, com manifesto publicado atomicamente fora dos originais. Referencia caminhos, sem copiar árvores de jogos; importações iguais reutilizam o ID. |
| `prepare CAMINHO [--cache CAMINHO]` | Um ELF64 PPU ET_EXEC big-endian legível: parsing, OPD/TOC/imports e geração AOT C pelo upstream. Recibos verificam hashes da entrada, adaptador, upstream e saídas. Retorna **3**, pois a compilação e certificação genérica de dependências continuam bloqueadas. |
| `prepare --fixture ppu\|spu [--build-dir CAMINHO]` | Gera, compila e vincula a fixture explicitamente sintética ao runtime existente. CMake/Ninja controlam invalidação incremental por compilador, headers, ferramentas e entradas. |
| `run --fixture ppu\|spu` | Confere upstream e hashes da fixture, executa o binário sintético e devolve seu resultado real. |
| `run CAMINHO` | Inicia o módulo nativo diagnóstico vinculado por hashes àquela revisão, ou retorna **3** se não houver módulo preparado. Suporte ausente interrompe com **86**. |
| `system` | Retorna **3**: boot VSH/XMB original e ciclo sistema/jogo ainda não implementados. |

### Diagnóstico de inicialização nativa

Forneça um ELF legível obtido localmente do seu original. A ferramenta portátil
oficial `RPCS3 --decrypt` pode obtê-lo; RPCS3 não é o backend de execução.
Não coloque ELF, chaves ou código gerado no Git. Gere AOT com `prepare EBOOT.elf`;
o JSON informa o cache mesmo retornando 3, pois a compilação ainda está pendente.
Depois:

```sh
python src/ps3native/cli.py prepare /original/PS3_GAME --build-native --elf /local/EBOOT.elf --aot-dir /local/cache-aot
python src/ps3native/cli.py run /original/PS3_GAME
```

A fatia offline inclui a entrada, pequenas tabelas OPD e destinos diretos.
Quando uma execução parar por destino PPU ausente, repita a preparação para
ampliá-la e recompilar incrementalmente. Não há compilação durante execução
guest, intérprete ou fallback JIT. HLE exige implementação auditada;
instruções/chamadas sem suporte interrompem com 86. A sessão confere hashes dos
originais, ELF, código gerado, binário, runtime e configuração, separa o HDD
gravável e para após 20 segundos ou quando os logs ultrapassam 1 MiB.
Início diagnóstico não comprova gameplay.

Códigos: **0** operação concluída; **2** entrada inválida/ausente, erro de I/O
ou ferramenta; **3** etapa de preparação/execução indisponível. Preparação e
execução das fixtures preservam os códigos reais do compilador/processo.
O ID considera nomes relativos, tamanhos, tipos e hashes; não autentica firmware.
Links/junctions e limites SFO/PUP inválidos são rejeitados. Reutilizar cache
exige conferir todos os hashes de saída; mudanças de entrada/adaptador geram
outro cache. Uma etapa interrompida não substitui caches válidos. A geração
copia temporariamente apenas um executável, limitado a 256 MiB, sem duplicar
jogos. Mantenha os originais estáveis durante a inspeção; não há snapshot
transacional do sistema de arquivos ou sandbox de segurança.

## Arquitetura e dependência

As sete fronteiras seguem o
[x360-native](https://github.com/fabegalo/x360-native), com
[ps2-native](https://github.com/fabegalo/ps2-native) e
[xone-native](https://github.com/fabegalo/xone-native) como referências:
launcher; conteúdo/catálogo; preparação/execução nativa; runtime/HLE;
Original GPU/Native GPU; sistema/jogos originais; supervisor/adaptadores.
Responsabilidades atuais e validação de novas decisões estão em [AGENTS.md](AGENTS.md).

O submódulo preservado e `deps.lock.json` fixam o ps3recomp em
**`e85647a33ce5f9391788f0e3f52ab395a7fe6a89`**, HEAD consultado em 29/11/2026,
posterior à versão v0.20.0.
Nove patches com hashes fixos separam geração AOT, PPU, SPU, memória/processos,
serviços LV2, RSX/D3D12, dispositivos host, clientes de firmware e sessão/host.
Os arquivos fonte de cada patch não se sobrepõem; o lock registra o hash de cada
patch e os hashes anteriores/posteriores de cada arquivo. As adaptações bloqueiam destinos PPU diretos/indiretos
ausentes, LV2 sem implementação e interpretação SPU; restringe HLE a serviços
auditados e preserva callbacks registrados de saída/spawn; usa contabilidade
real de memória e horário UTC correto no Windows. Não há runtime
duplicado. Registradores, VMX, endianness,
OPD/TOC e memória PPU, local store, DMA e canais SPU vêm do upstream. As fixtures
não certificam toda a ISA, exceções, SPURS, sincronização ou ponto flutuante.
O upstream contém intérprete e caminhos específicos por título; sua existência
não os autoriza como fallback de produção do ps3-native.

| Backend | Disponibilidade upstream / evidência |
| --- | --- |
| D3D12 | Windows; regressão de pixels validada localmente na NVIDIA RTX 4070. |
| Vulkan | Opcional somente no Linux: `-DPS3RECOMP_RSX_VULKAN=ON`; precisa de headers Vulkan; shaders guest precisam de glslang. Sem validação local. |
| Metal | Somente Apple; tradução de shaders guest precisa de glslang + spirv-cross. Sem validação local. |

Fidelidade Original e melhorias Native devem compartilhar contratos RSX e estado
coerente entre PPU/SPU/RSX. O M0 não cria renderer nem implementa melhorias Native.
A CI hospedada exclui execução do teste D3D12 porque não possui adaptador certificado;
o teste permanece obrigatório em uma máquina local com GPU apropriada.

## Validação e próximo bloqueio real

Windows x64 Release local, Clang 22.1.8, CMake 3.31.6 e Python 3.13.17:

- PPU: ELF PPC64 próprio → análise OPD/lifter upstream → compilação nativa →
  loader/dispatch upstream → resultado big-endian **42**. Controle com resultado
  esperado incorreto falha.
- SPU: instruções próprias → lifter upstream → execução nativa → MFC GET,
  incremento de quatro palavras e PUT; **16 bytes** conferidos em LS e memória
  principal. Controle com entrada corrompida falha. O teste linear não usa intérprete.
- RSX: comandos NV4097 e programas vertex/fragment do teste upstream → D3D12
  na GPU física → leitura de pixels. Quatro casos de profundidade Z16/Z24S8,
  **256 pixels por caso**: três desenhos brancos e um desenho ocluído preto.
- Catálogo/preparação: limites SFO/PUP, Unicode, idempotência, originais,
  revisões, alteração real do código gerado, cache e adulteração, comandos indisponíveis.
  O caso de symlink é pulado explicitamente quando o host não permite criar links.
- Runtime: chamadas ausentes/não auditadas e interpretação SPU interrompem;
  exclusão mútua real, callbacks, alocação/liberação e relógios são conferidos
  com contextos sintéticos.

As regressões públicas usam fixtures próprias. Um jogo retail fornecido pelo
usuário também foi testado localmente até o código original de inicialização
do CRT; código e resultados derivados permanecem ignorados pelo Git.
Nenhum SDK Sony foi usado. A compilação validada
localmente é Windows x64; Linux/macOS dependem da execução CI do commit exato.
Windows/Linux ARM64, variantes Intel/Apple Silicon e Steam Deck exigem evidência
própria; uma matriz de runners não comprova todas as arquiteturas ou execução.

A sessão local de **EL CHAVO KART (BLUS31198, 01.00)** chega ao CRT/construtores
PPU originais, metadados SFO e pool NP local sem login. Ela inicializa GCM, abre
a saída D3D12 real em 1280×720, mapeia 10 MiB de memória principal no IO RSX,
registra três framebuffers e executa uma fence por label e um comando de limpeza
de tela no FIFO RSX. O código original cria as threads `FlipPump` e
`_SPU_printf_server`, uma fila de eventos e uma porta conectada.
A `libsre.prx` original do firmware 4.93, autorizada pelo mantenedor, agora
fornece `cellSpurs`: 440 funções PPU e 149 exports compilados e separados do HLE.
Os inicializadores originais criam um grupo exclusivo com cinco SPUs e um grupo
normal com um worker. Os seis workers nativos entram no código SPU original do
firmware; o kernel chega a `0x13F4`. O join espera a conclusão real, e regressões
sintéticas de mailbox/reinício conferem os status de saída 42 e 17. STOP terminal
encerra a execução SPU pertencente ao engine, sem retomar os chamadores traduzidos.
Código transferido por DMA é preparado offline, identificado pelo conteúdo completo
carregado e conferido byte a byte na entrada/retorno das funções. Escritas retiram
código antigo de circulação; alterações de código ativo e destinos desconhecidos param.

Relatórios ZPASS e timestamps reais da GPU D3D12 agora respeitam a ordem dos comandos
sem apresentação antecipada. O teste na GPU física confere 4096 amostras visíveis,
zero amostras ocluídas e 256 após limpeza parcial de profundidade. Flips preparados
retornam os índices originais da fila e aguardam a submissão GPU. O backend atual
para explicitamente se houver mais de um quadro preparado em voo, até que as
superfícies de exibição sejam preservadas separadamente. Uma janela aberta ainda
não comprova um frame do jogo ou menu. El Chavo agora imprime
`FIOS 1.3.5 initialized` e lê português do Brasil do idioma da interface do host.
A instalação usa uma área temporária limitada no HLE: copia e sincroniza o ícone
original de 96.738 bytes e publica o diretório atomicamente com um SFO real.
O SHA-256 do ícone copiado coincide com o original. O boot seguinte preserva e
reconhece essa instalação. O estudo offline da interface de jogo do
`basic_plugins` original confirmou `sysSizeKB=3` para GAMEDATA; o tamanho de
conteúdo ainda não calculado permanece NOTCALC. Aquele boot pelo HLE parou em
`sceNpTrophyCreateContext`; seu caminho substituto de contexto/assinatura permanece bloqueado.
O cliente original autorizado de troféus (123 funções, 28 exports), o serviço
(2.076 funções, 61 exports) e a `libsysutil` (390 funções, 225 exports) agora estão
compilados e residentes localmente. A inicialização mais recente das bibliotecas
originais aguarda a área IPC nomeada que o VSH inicializa; a execução limitada de
30 segundos não alcançou um menu. O mapper LV2 respeita modos de criação/abertura,
tamanho, páginas, quotas e erros de objetos ausentes, sem fabricar uma página de
sistema. VSH e jogo carregam em `0x10000`. Memória e tabelas AOT por processo,
com aliases reais de memória compartilhada, passam nos testes sintéticos do
mesmo runtime. Workers PPU preservam seu processo, memória e pilha; chamadas reais
LV2 de criação, partida, join e saída de threads e os PIDs agora mantêm o isolamento.
Inicialização e exports PRX preparados têm estado separado em endereços iguais.
Controles negativos reproduziram acessos escalares e vetoriais à memória raiz.
O AOT estrito restringe o intervalo inline ao processo raiz; mapeamentos privados
usam os acessores do runtime com validação e coerência.
Operações vetoriais regeneradas e limpeza de linha usam o mesmo caminho coerente.
Pilhas e heaps registrados são consultados antes das alocações gerais; a busca
para assim que comprova a cobertura do intervalo.
Os demais HLE/LV2, SPU/RSX e a partida pelo CRT original continuam bloqueados
nesses processos. A execução simultânea de VSH e jogo originais permanece pendente.
Frames originais continuam sem verificação.

Outro diagnóstico limitado compilou todas as 12.116 funções do ELF original
VSH 4.93 e entrou em sua inicialização original, com prioridade, pilha e TLS do
ELF e `/dev_flash/vsh/module/vsh.self` em argv[0]. Canais de espera/sinalização
dos mutexes leves do kernel, parâmetros opacos do processo e portas de eventos
IPC nomeadas passam nas regressões compartilhadas. O VSH real passa por essas
operações, pelo registro de PRX residentes (484/486), pelo vínculo original de
exports/imports e pelo tratador original de imports não resolvidos. Os atributos
de controle do SELF original, vinculados por hash, preservam a decisão original
de permissão na limpeza de depuração (988); o alias TTY do upstream fica desativado
na execução estrita. O parser verifica a correspondência dos cabeçalhos SELF/ELF
e registra ambos os hashes; isso não verifica a assinatura do SELF. A criação
exclusiva de mutex nomeado usa o mutex real existente, verifica chave duplicada
e remove a chave na destruição final. Imports de abertura têm handles distintos
que retêm o mesmo objeto; mutexes adaptativos continuam bloqueados.
O VSH real agora chega a `sys_sm_get_params` (380, LR `0x000CA040`). Um único estado
de System Manager no LV2 é iniciado pela sessão host, recebe mensagens VUART do
serviço 11 e invalida sua disponibilidade ao reiniciar a sessão. No firmware 4.93,
os bytes 1/2, a palavra +4 e o doubleword +8 do payload produzem quatro saídas
big-endian **u64**, escritas na ordem de argumentos a,b,d,c. Regressões sintéticas
cobrem permissões, estado pendente/reset, mensagem de sessão antiga, limites,
escritas parciais e sentinelas. Ainda não há uma origem verificada para o payload
de partida local; a execução padrão para explicitamente nesse ponto, sem motivo
de boot padrão ou valores fixos do RPCS3.
O estudo offline localizou o produtor em `sysmgr_ss.fself`, embutido no ELF LV1
4.93 verificado (offset do ELF interno `0x211D40`). Seu construtor `0x80019DB4`
define versão 2 do payload e um byte reservado zero; a entrada host agora rejeita
outros formatos sem substituir o estado disponível. O emissor do serviço 11 em
`0x8001C188` obtém os dois bytes de motivo no estado do System Manager, o u32 de
uma resposta SYSCON `0x1310` (via `0x80022A50`) e o u64 do registro da LPAR ativa
em +`0x60`. Esses caminhos de dados estão comprovados; os valores de partida
ainda não: a resposta SYSCON e o estado específico da sessão não estão disponíveis
localmente.
O VSH foi regenerado para o pin `e85647a33ce5f9391788f0e3f52ab395a7fe6a89`,
recompilado em Release e executado novamente: a inicialização original ainda
chega ao syscall 380 e para explicitamente pela mensagem ausente (saída 86 após
1,171 segundos).
O reprodutor somente de leitura `tests/sm_params_ps3_probe.c` pode ser construído
com `make -f tests/sm_params_probe.mk`, usando uma instalação PSL1GHT existente.
Ele exige um processo com a permissão apropriada, registra os quatro u64 e as
sentinelas, e não concede privilégios. Os resultados precisam acompanhar hardware,
firmware e condições de partida. Aqui foi verificada apenas a sintaxe C/PowerPC:
o LLVM instalado não gera código PowerPC; não há probe vinculado nem resultados
de hardware. Nenhum menu XMB ou frame
original do VSH foi mostrado. Com o build local já vinculado ao VSH, a parada
é reproduzível por
`python src/ps3native/cli.py run .local/work/boot/firmware/system-game/vsh.elf --build-dir build`.
O diagnóstico explicitamente autorizado acrescenta `--experimental-sm-boot`:
somente no caminho VSH vinculado, fornece a=0, b=0, c=0x200, d=7, valores de
referência não verificados usados pelo [RPCS3](https://github.com/RPCS3/rpcs3/blob/master/rpcs3/Emu/Cell/lv2/sys_sm.cpp),
preservando a ABI original de quatro u64. Usa `.local/state-sm-diagnostic` e marca
o resultado `experimental_sm_boot: true`; overrides herdados e uso em fixtures ou
jogos são rejeitados. Outros serviços não recebem resultados experimentais.
Esse caminho real passou pelo 380 e revelou uma falha AOT nas tabelas de salto,
corrigida genericamente para bases constantes `lis/addi` e `lis/ori`. Essa execução
expôs o antigo pool global de 213 MiB: as alocações anteriores do VSH impediam sua
reserva seguinte de um contêiner de 213 MiB. O LV2 agora contabiliza reservas
pai/filho e quotas por processo em um único ledger, com propriedade das alocações
privadas, herança de quotas e proteção contra destruição com recursos ativos.
Regressões sintéticas verificam esgotamento, liberação, isolamento e devolução
exata de capacidade; não certificam execução simultânea de VSH/jogo. Reservas
vazias de endereços do mapper não comprometem mais RAM. Backing compartilhado entre
processos, liberação de reservas mapeadas e política de privilégios dos contêineres
ainda sem verificação param explicitamente. A quota inicial original do VSH segue
sem comprovação e não foi aumentada. O boot experimental repetido agora para nesse
limite explícito (saída 86 após 0,570 segundos), sem publicar a quota antiga de jogo
nem inventar ENOMEM. Os 59 testes Release locais passaram, incluindo verificações
reais de GPU D3D12. Essa evidência é de boot experimental, sem quadro XMB ou gameplay.
O estudo estático adicional do CoreOS local 4.93 decifrou `default.spp`
(`fd0de19b7c259c7550bd83303a71b9827d57c9005ad4076b24aedba7ae88e116`),
usando parâmetros do seu verificador SPU original; as duas seções passaram pelas
verificações HMAC. O perfil `PS3_LPAR` define uma área de modo real de 16 MiB e um
total dinâmico; `SCE_CELLOS_PME` define uma reserva de `0x660000` bytes. O System
Manager calcula o total da partição PS3 a partir de entradas `muN/size` do
repositório de hardware antes de descontar essa reserva; depois o LV2 contabiliza
sua própria memória. Esses campos não comprovam a quota livre inicial do VSH.
As entradas do repositório de hardware e a contabilização completa do boot do
kernel seguem sem verificação; a execução normal não aplica override de quota.
Decifração e integridade não equivalem a confiança na assinatura nem a execução
do código original.
Um diagnóstico adicional explicitamente autorizado usa `--experimental-sm-boot
--experimental-memory-boot` por até 20 segundos, com armazenamento separado em
`.local/state-memory-diagnostic`. Aplica a quota de referência não verificada de
240 MiB do RPCS3 ao mesmo ledger LV2 e marca `experimental_memory_boot: true`.
Overrides herdados, uso em jogos/fixtures e uso sem o perfil SM explícito são
rejeitados. O VSH real agora passa pela criação/início separados de threads PPU
(52/53), esperas de condições do kernel, carga de PRX em contêiner de memória,
imports originais com namespace/versão e pelo ciclo original de
início/parada/descarga da `libfs_utility2`. A descarga revoga a memória guest,
libera sua contabilização LV2 e rejeita chamadas AOT ativas ou antigas. Streams
de diretório preservam nomes UTF-8 e descritores compartilhados; os volumes
flash2/flash3 configurados retornam EBUSY verificado em mounts repetidos.
As rotas FAT e UDF auditadas do `C0000006` preservam os resultados embutidos
distintos EINVAL e ENOTSUP. O System Manager 382 registra a disponibilidade da
fila com seu predicado original de permissão, sem gerar eventos.
O módulo original seguinte, `sys_audio.sprx` (1.180 funções PPU preparadas e 116
exports), carrega e executa seu inicializador. As sessões atualmente configuram
nenhum periférico USB encaminhado (`usb_devices: "none"`). Os clientes USB têm IDs
distintos, esperas/encerramento reais, saídas coerentes em ordem e arrays vazios de
dispositivos intactos; perfis de permissão não verificados e encaminhamento físico
continuam bloqueados. O VSH real agora passa pela mudança ao vivo da prioridade
da thread 12 de 500 para 1. O mesmo runtime controla a admissão PPU nos checkpoints
AOT preparados offline, bloqueios/despertares e herança de prioridade dos mutexes;
prioridades privilegiadas usam o predicado do SELF original. Nenhum quantum de
timer é presumido. Workers sintéticos em processos distintos agora compartilham
os mesmos dois slots PPE e a ordem por prioridade; a partida completa de um
processo filho original permanece pendente.
O boot também passa pela busca/mapeamento de memória compartilhada, criação das
ACLs originais, grupo SPU residente de sistema e seu descritor original, criação
de event flag nomeada e pela worker de áudio de prioridade -200. Os parâmetros
de troca do SPU de sistema são preservados; executar esse protocolo configurado
ainda para explicitamente. Quatro de sete imagens SPU descobertas no VSH/áudio
estão preparadas; imagens sem suporte não são registradas. Um descritor sintético
separado executa e faz join por comparação exata com o código AOT; adulterações e
identidades ambíguas são rejeitadas.
O VSH real agora inicializa/importa seu contexto RSX Audio único no LV2 (128 KiB),
conecta três filas originais e prepara a entrega de interrupções. IDs, saídas
endian, endereços dos buffers DMA, gerações das filas e revogação do mapeamento
foram testados; o mixer HLE não pode executar enquanto o contexto original possui
a saída. Um teste real no Windows também verifica a reutilização da saída após
finalizar o dispositivo original.
O kernel original envia pedidos iniciais de preenchimento ao armar o DMA;
eles agora são entregues separadamente das conclusões de reprodução. O VSH real
passa pelo início do módulo original de áudio, registra seus drivers USB e publica/
consome o serviço original de áudio por eventos config do LV2. As regressões cobrem
filas reais, cópias dos payloads, cabeçalhos endian, registro/remoção, assinaturas
tardias e consumo dos eventos em falhas de tamanho/cópia. Listeners one-shot com
correspondência e filas cheias ainda param explicitamente. A rota Bluetooth está
explicitamente vazia; endpoints de áudio ausentes retornam o erro original auditado
sem alterar as saídas. O VSH real passa por `sys_storage_configure_medium_event`
(612) e pela abertura do mutex nomeado. Um catálogo LV2 único atende os três
tradutores existentes de filesystem e publica pelo config as mudanças reais dos
diretórios que sustentam HDD/flash/disco. Gerações de filas, ordem de remoção/inserção,
falha de cópia, caminhos Unicode e leituras reais foram testados; setores brutos
e geometria continuam bloqueados. Imports de mutex têm handles distintos para
o mesmo objeto, preservando a condição após fechar o handle criador.
Sem a exceção do modo de produto, a parada real permanece em
`sys_ss_get_cache_of_product_mode` (873, LR `0x0052BDE8`).
O kernel 4.93 consulta `ss/param/product/mode` no repositório LV1, copia um byte
e usa `0xFF` se a leitura falhar. Nem o valor do nó nem essa falha foram comprovados
para a sessão. O [`0xFF` fixo do RPCS3](https://github.com/RPCS3/rpcs3/blob/master/rpcs3/Emu/Cell/lv2/sys_ss.cpp)
não é evidência de hardware. A ordem da permissão/whitelist e o EINVAL de argumento
nulo estão implementados; a consulta sem fonte continua bloqueada sem escrever.
A opção separadamente autorizada `--experimental-product-mode` exige
`--experimental-sm-boot`, limita a sessão a 20 segundos, usa
`.local/state-product-mode-diagnostic` e marca `experimental_product_mode: true`.
Somente o syscall 873 recebe o byte explicitamente não verificado `0xFF`; flags
herdadas, boot de fixtures/jogos e perfis inválidos são rejeitados. Isso não amplia
a exceção para outros campos de firmware, GPU ou áudio.
O VSH real com os três diagnósticos autorizados passa pelo 873, inicia mais threads
originais e para em `sys_storage_get_device_info` (609, thread 25,
LR `0x0050F124`) para a flash `0x0100000000000001`. O resultado de 64 bytes inclui
quantidade de setores em `+0x28`, tamanho dos setores em `+0x30` e flags em `+0x38`;
este chamador do VSH lê a flag `+0x3A`. Volumes em diretórios não fornecem geometria
ou flags verificadas de dispositivo de blocos. A permissão root e o EINVAL de
controlador ausente foram testados; dispositivos conhecidos sem metadados continuam
parando sem alterar a saída.
A opção separadamente autorizada `--experimental-pause-threads` exige
`--experimental-sm-boot`, um VSH original vinculado e duração de até 20 segundos.
Ela usa `.local/state-thread-pause-diagnostic`. As barreiras de entrada de serviços
não implementados e a falta de metadados em storage-info suspendem somente a thread
chamadora, sem executar a operação, escrever saídas ou devolver resultados. Outras
threads mantêm os dois contextos PPE disponíveis; wakes comuns não retomam as
threads suspensas. Relatórios GPU, argumentos inválidos, violações de ownership e
código AOT ausente continuam parando explicitamente. O supervisor encerra o
diagnóstico e registra `paused_threads`; `reported_cia` pode estar desatualizado
porque o AOT não atualiza CIA a cada instrução. A suspensão altera a temporização
e não comprova comportamento do PS3.
O perfil explicitamente autorizado `--virtual-storage` acrescenta duas imagens
FAT16 persistentes para a flash gravável, em estado separado
`.local/state-virtual-storage` (`.local/state-virtual-storage-diagnostic` com os
diagnósticos do System Manager). Cada imagem tem 32.768 setores reais de 512 bytes,
clusters de 2.048 bytes, duas FATs e raiz fixa. Esses parâmetros definem dispositivos
virtuais; não foram medidos em PS3. Estado anterior em diretórios, firmware e saves
não são migrados nem sobrescritos. O catálogo único de mounts e a tabela existente
de descritores LV2 atendem os arquivos/diretórios das imagens; operações ainda sem
suporte param, sem fallback para diretórios host. Criação, truncamento, leitura,
escrita, seek, stat/fstat, enumeração e sync usam entradas e cadeias FAT reais.
Os modos root auditados `0700`/`0600` viram atributos FAT; o stat aplica as regras
do kernel 4.93 (diretório `0711`, arquivo `0600`). O setor vem do BPB, o tamanho de
diretório dos clusters alocados e as datas dos campos FAT em disco. Nomes Unicode
longos, espelhos de alocação, exclusão entre sessões, substituição atômica,
crescimento, esgotamento e imagens inválidas têm regressões focadas. Este perfil
FAT16 limitado não certifica FAT geral nem armazenamento físico do PS3.

O VSH original concluiu a inicialização do registro e persistiu seus próprios
dados na imagem, depois leu os layouts originais de 480p/720p/1080p/272p pela
`/dev_flash` somente de leitura. O último diagnóstico limitado inicializou D3D12
na RTX 4070 e atingiu o limite do supervisor (20,149 segundos incluindo encerramento),
com as threads de storage info/configuração ainda suspensas (609/610) e a thread
principal agora no syscall 867, pacote `0x19004`, LR `0x0047FA90`. O caminho original
`0x2294DC -> 0x22A6A8 -> 0x22B49C` copia oito bytes da resposta do serviço seguro
somente após sucesso. O LV1 original identifica a operação de oito bytes como
`aim_get_ps_code` (`0x80001610` no serviço interno). O produtor e os dados de
sessão ainda não estão implementados;
não foi substituído nenhum dado de console/modelo nem uma resposta de sucesso.
AIM e isoldr originais foram preparados offline por AOT no domínio isolado e
compilados com o toolchain Windows x64 Release existente; nenhum foi vinculado ao
boot do VSH nem executado. A mesma tabela SPU agora separa as imagens isoladas do
despacho GameOS; continuações STOP compiladas validam NPC e destinos de retomada.
Canais isolados e DMA desconhecidos continuam parando explicitamente; o isoldr usa
os canais privilegiados 64/73, cujo produtor da sessão ainda não foi comprovado. Antes
de iniciar o AIM, o LV1 original também solicita dados EID criptografados pelo
serviço `0x17000` (pacotes `0x17001/0x17002` em `0x800036B4/0x800035CC` no serviço
interno). Os dados do aparelho e as entradas da sessão segura correspondentes
não estão estabelecidos pelas imagens de firmware preparadas. Não é forçado um
erro de dados ausentes para selecionar o fallback do VSH.
Os 81 testes passaram, seguidos das regressões focadas de isolamento após a inclusão
das proteções de canais. Preparação e compilação não comprovam execução do serviço seguro. Nenhum quadro da XMB ou menu de jogo foi
comprovado.
`make -f tests/product_mode_probe.mk` e `make -f tests/storage_info_probe.mk`
compilam sondas somente de leitura com PSL1GHT existente. A sonda de armazenamento
aceita um ID hexadecimal opcional e captura os 64 bytes;
`storage_info_probe.elf --stat /dev_flash2/etc/backup` captura os 52 bytes de stat
com canários, incluindo `st_blksize` em `+0x2C`, sem modificar o volume.
`storage_info_probe.elf --appliance-info` captura os oito bytes e o status do syscall
867, pacote `0x19004`, com canários ao redor.
Registre firmware/hash,
modelo, autoridade e condições de boot com cada JSON; permissão negada não comprova
um valor. Nenhuma sonda foi compilada com PSL1GHT ou executada em PS3; as verificações
locais de sintaxe para PowerPC passaram.
O consumo host do áudio, a sincronização do SPU de sistema e as interrupções de
conclusão da reprodução ainda precisam ser conectados. Não são fabricados amostras,
timestamps ou conclusões. O relógio/formato PCM inicial de AV ainda precisa de uma
fonte que comprove o estado de boot; a
[referência de registradores da Sony no Linux](https://github.com/torvalds/linux/blob/master/sound/ppc/snd_ps3_reg.h)
documenta campos/reset, mas não a configuração herdada nessa chamada do VSH.
`ps3-native-contracts rsxaudio active` verifica o reset dos rings ativos e os pedidos
iniciais sem arquivos originais. A comparação com hardware/referência precisa do ring serial
e dos registradores AV `0x6000`, `0x6004`, `0x6200`..`0x6800` nessa mesma chamada.
O VSH não produziu quadro XMB nem áudio original. As regressões Windows Release
incluem testes reais na GPU D3D12; isso valida boot original experimental,
sem certificar gameplay.
O comando público `system` permanece bloqueado.
O TTY preserva bytes binários e quantidades reais. A consulta somente de leitura
valida caminhos, categoria SFO e buffers; diretórios vazios não são instalações.
Escritas em diretórios host continuam restritas ao mkdir auditado e à instalação
ativa; escritas na flash virtual explícita usam a imagem FAT. Links, substituição de metadados
e excesso do orçamento diagnóstico param explicitamente. Chamadas LV2 e HLE
compartilham descritores, contagens e escritas coerentes na memória guest.
O idioma usa valores suportados da configuração/host; outras preferências e
idiomas sem mapeamento param explicitamente.

As 47 imagens SPU ELF descobertas no jogo, duas ELF embutidas no firmware e dois
payloads brutos verificados estão compilados localmente: 51 registros com hashes
de entrada/ferramentas/saídas. Limites explícitos separam código original de dados
constantes em quatro payloads; todos os dados carregados são preservados. Isso
comprova preparação, sem certificar fluxo completo, ISA, frames ou gameplay.

Um teste local de inicialização de **Angry Birds Trilogy (BLUS31054, 01.00)**
compilou 15.735 funções PPU; o cache atual registra todos os onze programas SPU
descobertos, incluindo firmware. A cobertura de preparação não certifica todos
os caminhos em execução. O EBOOT real imprimiu `Engine started`, inicializou o serviço
SPU e passou pelo módulo HTTP `0x0001` usando os vínculos AOT originais de
`libhttp` (HTTP e HTTP Util na mesma imagem) e `libssl`. O cliente ATRAC3plus,
ADEC comum e os provedores ATRAC3/ATRAC3plus originais concluíram sua inicialização.
O vínculo compartilhado de dados PRX resolve referências opcionais ADDR32 e
exports opacos; alterações de código, addends diferentes de zero e TLS continuam
sem suporte. A `sys_lv2dbg` CEX original também concluiu sua inicialização,
selecionada pelos parâmetros opacos do processo e pelo arquivo real de boot no HDD.
Seu syscall 956 retorna o `ENOSYS` verificado no kernel retail 4.93, sem acessar
argumentos. Os clientes originais auditados de música, RESC, usuário/NP,
AV chat, PAMF/SAIL, fibers, GEM, câmera e entrada agora passam pela sequência de
módulos solicitada no boot. O EBOOT real imprime `Modules loaded` e
`SPURS initialized`, abre o backend D3D12 e executa os primeiros comandos RSX,
com conclusão de fence de semáforo. Os contratos compartilhados do LV2 preservam
parâmetros opacos do processo, verificações de privilégios autenticados,
assinaturas de configuração e o estado de entrada sem proprietário. O modo RSX
`0x800` seleciona o caminho original de notificações mascaradas. O boot real
preserva agora a superfície D3D12 real de profundidade/stencil do tile modo 9
(VRAM `0x740000`, tamanho `0x3A0000`, pitch `0x1400`). Acessos CPU/SPU que exigem
conversão física de compressão ainda não verificada param explicitamente, assim
como mudanças de propriedade com dados e uso de ZCULL sobreposto sem invalidação
verificada. Aliases ZCULL sem uso podem ser configurados e uma região pode ser
usada enquanto as demais não têm histórico de draws; o uso pendente ou concluído
de ambas ainda exige invalidação verificada. Consultas reais da GPU verificam
4096 amostras visíveis e depois zero ao limpar somente o contador de relatório.
Mudanças de contexto consomem primeiro os comandos FIFO pendentes. O pacote RSX `0x108` agora ativa/
desativa o VBlank do scanout primário sem zerar contadores. Esperas/posts de
semáforo LV2 reservam tokens para waiters em FIFO ou prioridade guest, com
cancelamento por timeout e verificação de overflow. Com o bootstrap host anterior,
o boot real inicia workers de tarefas, carregamento e descompactação e abre `stream.dat`. O NetCtl original
(131 funções AOT, 31 exports) inicializa usando o registro local de 32 callbacks
de clientes do Sysutil, auditado; estados de rede e transporte VSH não são inventados.
Esse caminho parava no NP em `_sys_heap_create_heap` (`0xB2FCF2C8`). O CRT
original da `liblv2`, já autorizado (330 funções AOT, 157 exports), agora executa
pelo loader existente, inicializa memória de TLS/heap e registra `cellProcessElf`
e `sysPrxForUser`. O registro combinado do ELF preserva campos ignorados e
intervalos nulos; o syscall 462 retorna o `ENOSYS` original do varejo 4.93 sem
tocar nos argumentos. O LV2 agora controla IDs, carga em lote e o protocolo de
início original em duas fases dos PRXs preparados; exports são vinculados antes
da inicialização original, e a ponte AOT de imports preserva o slot de TOC do
chamador. A consulta auditada de identidade usa os metadados de autoridade do
SELF original. O produtor offline do Sysutil agora cria o transporte original
com dois bancos de memória compartilhada e mutexes/condições nomeados no LV2.
Os clientes mantêm sua inicialização e IPC originais por AOT; pedidos desconhecidos
param com captura limitada do pacote, sem resposta fabricada. Imports de condições
retêm seu mutex pai e compartilham esperas/sinais reais. O loader registra
`_sysProcessElf` a partir dos metadados `PT_PRX_PARAM` validados; cada ELF residente
mantém seus imports e tratador de erro dentro do mesmo processo.
O boot real do Angry Birds agora conclui o Sysutil original e os sete PRXs básicos,
vincula 23 bibliotecas de imports do EBOOT e recebe o controle do CRT original.
Cinco kernels SPURS originais agora executam. Os clientes originais RTC, HTTP/SSL,
ATRAC, música, gestão de jogo e configuração AV iniciam. A consulta de nome no LV2
retorna o ID realmente carregado ou o erro original de módulo ausente, por processo.
O jogo consome respostas PARA originais de quantidade, estado e informação dos
dispositivos de vídeo. A saída virtual nativa aprovada expõe o modo 720p RGB
existente, sem conector AV de PS3 ou sessão KSV protegida. A cor indisponível usa
a representação auditada no VSH original; a latência é seu padrão de software,
sem alegar medição do monitor host. O pedido permanece pendente durante a
inicialização do backend. Os controles de wrap do ring, payload inválido e
dispositivo ausente passam. A configuração `SET 0x4B07` confirma somente o modo
nativo já ativo após a disponibilidade do backend; mudanças de modo e opções
sem auditoria param. O jogo consumiu essa resposta e continuou a inicialização
RSX. As referências de função com flag `0x2000` agora usam OPDs locais preparados
pelo mesmo despachante de namespace, versão e ciclo de vida, separados dos exports
originais. O jogo real passou pelo callback e chegou ao pedido original
`GAME/bootCheck`, seguido de `GAME/close`, consumindo ambas as respostas pela mesma
transação HLE de conteúdo. O boot de disco usa espaço livre medido e os campos de
tamanho deixados em zero por basic_plugins/VSH originais; o cliente preserva o
argumento dirName de disco. O jogo abriu stream.dat e iniciou mais workers.
Também consumiu as respostas originais de inscrição/status do NP Manager e
contexto/presença do NP Basic. O servidor mantém os registros offline, rejeita
IDs repetidos de nove bytes e entrega uma única conclusão da presença vazia
pela fila LV2 original; falhas da fila não publicam sucesso. O status NP permanece
offline sem sessão autenticada. As consultas originais de nome atual e `USRI/getList` agora usam os perfis
persistidos e a seleção local. `.local/state/current-user` contém o ID de oito
dígitos; `dev_hdd0/home/<id>/localusername` guarda o nome em até 63 bytes UTF-8.
Isso não cria uma conta NP. Cache NP ausente retorna o erro original de arquivo;
caches existentes que exigem decodificação continuam bloqueados. O jogo consumiu
`GAME/open` para dados pela mesma transação HLE, com espaço livre medido e os
campos originais de RET_NONE. A inicialização normal/promoção e as consultas de
propriedade/enumeração Move do GEM seguem o contrato auditado no kernel; as
rotas USB/Bluetooth desativadas não expõem dispositivos Move. As preferências
de input usam `on`/`off` persistidos em `.local/state/pad-rumble` e
`.local/state/magnetometer`; ausência ou valor inválido bloqueiam a consulta.
O IPC original e as chamadas HLE compartilham esses valores e a faixa corrigida
de erros comuns de Sysutil. Desconectar uma porta de todas as threads SPU remove
os vínculos sem descartar eventos já enfileirados. O reinício original em
`0x808`, duas imagens SPU do jogo e o kernel de jobs/overlay inicial do GEM
agora têm preparação offline verificada: onze imagens sem instruções sem suporte.
O reinício verificado do loader agora usa o despachante de reset da pilha SPU
existente, inclusive nas chamadas indiretas estritas. O servidor Sysutil compartilha
a propriedade e a fila de waiters do mutex guest, evitando perder a notificação
de resposta. Consultas de idioma preservam as codificações de compatibilidade do SDK.
O servidor offline Sysutil agora autentica assinaturas de comunicação de troféus
com HMAC-SHA1 e RSA/PKCS#1 no Windows, usando parâmetros do `np_trophy_util.prx`
local verificado por hash (`PS3_NATIVE_TROPHY_SERVICE_PRX` na configuração).
Esses parâmetros derivados do firmware permanecem locais e não podem ser distribuídos.
O cliente original AOT consumiu alocações reais de contexto e handle e a consulta
de espaço necessário (`NPTR/o`). A preparação autentica o catálogo assinado do TRP
(`PS3_NATIVE_TROPHY_PACKAGE`); a execução confere seu hash e mede a unidade de alocação
do filesystem real. O serviço offline grava o TRP vinculado por hash e um banco HLE
por usuário em `/dev_hdd0/.native-trophies`, valida ambos ao reabrir e entrega o
progresso real da instalação pelo protocolo original de eventos LV2. Quantidades,
graus, flags de troféu oculto e vínculos de platina vêm do catálogo autenticado.
Bancos protegidos de troféus do VSH continuam sem suporte e são preservados; o
formato HLE nativo não afirma compatibilidade com eles.
O Angry Birds consumiu a reserva SAVE offline, a inicialização
do backend, os metadados de save ausente e o cancelamento do callback original.
Agora consome a instalação dos troféus (`NPTR/i`) com a resposta original aninhada
`platinumId/flag_id`. O consumidor original de callbacks agora abre os objetos de
mutex/condição Sysutil verificados e conecta os dois bancos IPC. Leituras SPU
GETLLAR estritas usam o mesmo lock de linha dos escritores; um controle negativo
concorrente reproduziu leituras incompletas de 128 bytes antes da correção.
O boot real passa pela antiga assertiva SPU, entrega callbacks de troféus, inicia
threads de carregamento e consome a consulta do estado de áudio nativo. Apresenta
seu indicador de carregamento em 1280×720 nas capturas reais do D3D12. O último
boot anterior à integração do serviço de áudio alcançou esse ponto em 13,7 segundos
após corrigir varreduras excessivas de validação de memória; parou pela ausência da
fila MIOS2. O caminho supervisionado de áudio agora executa o CRT, `sys_io` e o início
do `sys_audio` originais num processo guest isolado. O código original cria MIOS2;
suas workers, inicialização USB e reserva de buffers executam no mesmo LV2.
A inicialização original agora termina: cria e configura o grupo SPU de sistema
`0x20A`, inicializa o mapeamento RSX Audio por processo e recebe a notificação
original de preenchimento. O jogo abre a event flag MIOS2 nomeada e o backing real
do serviço por referências próprias do processo. As visões preservam dados,
permissões, uma única cobrança e a invalidação de reservas PPU/SPU. O executável
principal usa a mesma VM gerenciada; segmentos ELF, TLS e pilhas têm alocação
explícita. O boot real lê `audio.pck` pelo controle original de leitura por offset
`0x8000000A`, preservando a posição e publicando a contagem real de bytes. Passa
pela limpeza de event flags próprias e pelo pedido MUSC de política de música
de fundo; reprodução de uma faixa de fundo continua sem suporte. A descoberta offline
agora preserva tabelas delimitadas de um único construtor/destrutor, incluindo o
destino SPU `0x066E0`. Quando uma escrita Bink original reutiliza bytes inativos da
seção `.reload`, o despacho preserva os outros segmentos verificados e compara todo
o segmento de destino; código alterado e substituições DMA de origem desconhecida
continuam rejeitados. O boot real na RTX 4070/D3D12 chega à tela de título animada
original, **PRESS START BUTTON**, confirmada por leitura da GPU e pelo usuário.
A fila compartilhada do RSX agora retém notificações pendentes quando fica cheia
e aguarda os callbacks anteriores antes de alterar seu argumento compartilhado.
Start físico e sua liberação chegam ao jogo pelo cliente `sys_io` original AOT
e pela ponte LV2 do dispositivo. O jogo consome o erro original de sujeito NP
ausente, a reserva SAVE dos tipos 0/1, os metadados de save ausente e a finalização
normal da operação de leitura. O diagnóstico explícito de entrada no Windows também
registra um controle de software LDD original; o gerenciador nativo atribui sua porta
lógica quando a XMB está inativa. Comandos limitados passam pelo registro, inserção
e leitura originais AOT sem exigir um controle físico. O Start real completou três
transferências SAVE e sua publicação atômica, incluindo a opção original `0x112`.
Os menus originais de jogo, episódio e fase respondem ao X; a introdução da fase 1-1 roda.
O cliente original carregou 53.749 bytes autenticados do save e depois recriou os
dados com `reCreateMode=2`, concluindo a substituição antes de carregar a fase 1-1.
As fixtures SAVE nativas cobrem staging durável, transferência binária com
espera por espaço no ring, contagem exata, arquivos normais e seguros autenticados,
publicação atômica e recarga de metadados. Esse formato HLE fica em `.native-savedata`
no HDD configurado, sem imitar SFO/PFD ou identidade de aparelho. Saves protegidos
de PS3 são preservados. Leituras nativas seguras/normais autenticam os dados antes da
publicação; a recriação retém a revisão anterior até o commit. Outros modos de atualização,
envelopes de erro de leitura e recuperação de transferências interrompidas continuam
bloqueados. Gama identidade `1.0` usa o estado de vídeo existente; outros valores
continuam bloqueados no D3D12. Criação, leitura segura e recriação foram validadas no
título original. O despachante SPU compartilhado mantém código DMA relocável
verificado em múltiplas posições da memória local; 37 imagens SPU originais
executam no caminho do título e da carga da fase. PCM estéreo original não nulo
chega à saída WASAPI existente, que confirma a retirada de frames submetidos.
Audibilidade e fidelidade do áudio decodificado seguem sem verificação.
Classic 1-1 chegou à tela original **LEVEL CLEARED** com **29.850 pontos**:
a entrada LDD controlou mira e lançamentos, a torre caiu e o porco foi derrotado.
O cliente original publicou seus três arquivos de save e desbloqueou os troféus 1 e 47.
Continue então carregou Classic 1-2 com seu cenário e HUD originais.
O adaptador LDD limitado aceita quatro eixos e sequências que soltam o botão mantendo
o analógico. Isso valida esta fase local, sem certificar compatibilidade geral dos títulos.
A operação NPTR `7` offline agora grava o progresso antes da resposta original de platina.
O formato nativo `PS3NTRP2` mantém ticks reais do RTC comum, integridade e substituição
atômica; estados V1 sem desbloqueios continuam legíveis. Platina automática por vínculo ao pai
e seu incremento auditado de um segundo têm regressões sintéticas.
Não se afirma relógio seguro nem exibição do pop-up original da VSH.
O cenário preto vinha da confusão entre COLOR_FORMAT do NV308A e FORMAT do NV309E:
POINT era perdido e parâmetros sobrescreviam instruções fragment. A rota estrita
agora acompanha os objetos originais auditados e preserva os destinos. Uma regressão
FIFO cobre rebinding, instruções ao redor e ciclo de vida; objetos/formatos desconhecidos param.
O produtor independente do [PSL1GHT](https://github.com/ps3dev/PSL1GHT/blob/master/ppu/librsx/commands_impl.h)
confirma o protocolo de destino alinhado mais deslocamento em pixels; não foi usado código do RPCS3.
As regressões cobrem entradas PPU/TLS isoladas, início PRX não residente e revogação,
handles de eventos/mutexes/condições/semáforos por processo, referências de event flags,
descritores SPU imutáveis, mapeamentos RSX Audio, USB, memória e notificações
IPC reais. Imagens AOT originais com PCs guest iguais têm símbolos host distintos.
God of War I abre `gow1.psarc`, carrega os módulos
NP/vídeo originais e autentica seu contexto de troféus. Joins pendentes de grupos SPU
liberam seus lugares na PPE; esperas lwcond originais usam as filas de mutex existentes,
incluindo prioridade, transferência, timeout e destruição com referências retidas.
Leituras da memória local SPU e escritas do mailbox de quatro palavras usam o
contexto AOT em execução; as SPUs originais imprimem `Renderer_SPU: Startup`.
God of War I consome a instalação nativa de seu conjunto de 36 troféus e libera
contexto e handle. Em seguida chega à configuração gráfica e para num tile modo 7,
`C32_2X1`: o contrato de compressão física e disposição das amostras ainda não foi
verificado. Menu e gameplay não foram verificados. O boot seguro do VSH original continua
como caminho separado não resolvido. Repetições de carga, remoção de dados, rollback e opções de início sem suporte
continuam parando explicitamente. A validação Windows x64 Release cobre 139 CTests,
incluindo regressões D3D12 com GPU real, ciclo de vida IPC e controles negativos
dos metadados de processo, no ps3recomp `e85647a33ce5f9391788f0e3f52ab395a7fe6a89`.
Trocas de rede/TLS, fidelidade do áudio decodificado e compatibilidade geral de gameplay
seguem sem verificação.

Um diagnóstico limitado de entrada do processo filho também compilou todas as
12.884 funções do `GOW1.self` original. Caminho de boot, prioridade 1001 e pilha
de 32 KiB correspondem à chamada exit-spawn do seletor original; isso ainda não
implementa o ciclo de vida do processo pai. O filho real inicializa SPURS/FIOS,
abre `GOW1/exec/gow1.psarc` e inicia os módulos originais `libvdec`/`libsmvd2`
por AOT quando solicita sua carga. A saída do decodificador não foi verificada.
O cliente `sys_fs` original usa o armazenamento HLE existente por despacho LV2
direto, evitando recursão no vínculo de imports. Contêineres de memória e controles
de filesystem somente de leitura têm regressões compartilhadas. Após recompilar
o filho e os clientes originais para o pin atual, o CRT original agora entra na
`libsysmodule` com os atributos SELF verificados do filho. Seu inicializador
original da `cellSysutil` aguarda o produtor IPC do VSH; o diagnóstico de
30 segundos expira antes da entrada do jogo. Nenhum menu ou gameplay foi mostrado.

O novo **God of War Collection (BCUS98229, 02.00)** tem catálogo somente de leitura
e quatro ELF PPU extraídos localmente e validados estruturalmente. O EBOOT inicial
tem 9.951 funções PPU compiladas localmente e 13 programas SPU mais duas variantes
de código AOT verificadas preparadas,
incluindo o firmware SPURS original. A `libnet.prx` original autorizada também
está vinculada por AOT: 358 funções PPU, 100 exports e a entrada original de início.
O boot passa pelo caminho de inicialização dessa biblioteca e lê
`defaultSettings.cxml`. Reconhecer as pilhas realmente alocadas para callbacks
corrige o EFAULT que impedia a inicialização do SPURS e da biblioteca de som.
Os seis workers SPURS originais agora iniciam; o mixer estéreo do host inicia
e uma porta guest de oito canais é aberta. O kernel WWS original agora trata
interrupções DMA usando suas rotinas de preservação/restauração em LS 0x3FEC0.
As variantes compiladas offline conferem os 320 bytes reais e o vínculo ao dono
residente a cada chamada, inclusive com cache ativo; bytes desconhecidos param.
A preparação compartilhada também compila entradas de retorno de chamadas para
retomar tarefas SPU. A porta de oito canais inicia com mistura estéreo verificada
e consumo real no host. SCREAM inicializa e o boot lê/descomprime dados. A consulta
de controles informa conexões e recursos medidos no host, sem porta implícita
nem suporte inventado a pressão/sensores. A configuração de portas preserva os
modos solicitados separadamente das capacidades medidas, inclusive sem controle conectado.
A `libgcm_sys` original agora é compilada, vinculada e iniciada por AOT
(262 funções PPU, 102 exports). Sua ponte LV2 fornece alocações RSX com respaldo,
fila real de interrupções, mapeamentos IO, labels/relatórios compartilhados,
controle FIFO, tiles sem compressão e buffers de imagem. O boot em VSYNC abre a janela D3D12.
Aquisições de semáforo aguardam; liberações de backend exigem conclusão real da GPU.
Pacotes básicos de controle agora entregam botões/sticks medidos e erros de conexão;
a vibração valida a ABI de 8 bytes e o resultado do host. Pacotes estendidos de
pressão e sensores continuam bloqueados. Contextos DMA da FIFO distinguem semáforos
do dispositivo e dos relatórios; a inicialização original passa pela espera de prontidão.
ZPASS usa consultas de oclusão concluídas no D3D12 e timestamps reais da GPU em
nanossegundos; a época desse relógio não foi comparada ao NV47. Os tipos 2–5 sempre
param, inclusive após reset e em intervalos vazios/desativados: a resposta zero
anterior foi removida porque seus bits não foram verificados. Habilitação, desativação
e reset preservam a ordem e o acumulador independente de ZPASS. O RSX controla o
relógio de vídeo guest de 60000/1001 Hz.
A fila original aguarda a conclusão da GPU e o próximo VBlank elegível; o D3D12
apresenta o buffer escolhido e o LV2 entrega os eventos originais de interrupção.
Referências da FIFO exigem conclusão da GPU. Regressões com GPU real verificam buffers
renderizados preservados e a leitura atualizada de VRAM escrita pela CPU.
O God of War produziu duas apresentações pretas por esse caminho. O setjmp/longjmp
original continua inteiramente AOT: pontos de retorno preparados ficam vinculados a
frames ativos, pilhas, threads e contextos guest; o salto abandona as chamadas host
intermediárias e preserva o estado restaurado. Destinos de outro contexto, expirados
ou sem preparação param. O boot real passa pela recuperação JPEG e pelas sondagens de
caminhos relativos (ENOENT, sem resolução no host) e pelo pacote RSX `0x301`.
As regiões ZCULL usam uma única tabela no RSX; o D3D12 conclui o trabalho anterior
antes de publicar o vínculo e preserva superfícies separadas de profundidade/stencil
entre trocas de região. Regressões reais na RTX 4070 verificam amostras, stencil,
religação e rejeição de superfícies sem inicialização ou incompatíveis. Aliases,
formatos e contadores sem suporte param explicitamente. Uma regressão com duas
threads reproduz e corrige o deadlock entre FIFO e título da janela: somente a
thread da janela atualiza seu título. O diagnóstico anterior chegou ao intervalo
com geometria ativa de `ZCULL_STATS` (`0x1800`, argumento `0x02000640`). O boot real
atual para na primeira consulta desse tipo, sem publicar um valor de reset não
verificado. Nenhuma nova apresentação ou menu foi verificado. Conditional rendering
resolve o endereço DMA do relatório, aguarda a GPU e mantém o predicado até o próximo
comando de habilitação. Testes reais de GPU/FIFO verificam geometria visível/oculta,
acúmulo, relatórios guest em memória principal/local, endianess, fences e limites.
Uma regressão focada na RTX 4070 também verifica os bytes de textura D24S8 → RGBA
para oito padrões de profundidade/stencil nos 4096 pixels, fences concluídos e
nenhuma apresentação; um resultado esperado de stencil adulterado deve falhar.
Isso não valida o formato físico comprimido nem sua coerência com CPU/SPU.
Somente um contexto RSX LV2 ativo tem suporte; troca de contextos, Z16/MSAA vinculados,
aliases de regiões e importação de profundidade sem inicialização continuam pendentes.
Use `run ... --enter-button cross`
ou `circle` explicitamente; idioma/região não inferem a preferência. Não há interpretação.
A auditoria usa [RSXZCULL.cpp do RPCS3 em 8d6b42e](https://github.com/RPCS3/rpcs3/blob/8d6b42e78adae5cc4685b45ecf2f370273e91810/rpcs3/Emu/RSX/RSXZCULL.cpp),
seus chamadores RSX/LV2/Vulkan, [as definições PSL1GHT](https://github.com/ps3dev/PSL1GHT/blob/master/ppu/include/rsx/gcm_sys.h)
e os PRs [10823](https://github.com/RPCS3/rpcs3/pull/10823) e [12645](https://github.com/RPCS3/rpcs3/pull/12645).
Nenhum código GPL foi incorporado.

| Relatório | Comportamento da referência | Evidência no ps3-native |
| --- | --- | --- |
| 1: ZPASS | Amostras reais ou aproximação booleana opcional | Contagens reais de GPU, uma amostra; sem substituição booleana |
| 2/3/4: ZCULL_STATS/1/2 | Explicitamente não implementados; sentinelas conforme ativação | Bits NV47 desconhecidos; nenhum resultado guest publicado |
| 5: ZCULL_STATS3 | Aproximação por visibilidade invertida | Semântica de hardware desconhecida; nenhum resultado guest publicado |

`ps3-native-rsx-reports probe` gera JSONL da mesma cena 64×64 usada por
`tests/zcull_ps3_probe.c`, incluindo oito regiões, visibilidade, reset e troca de
superfícies. Com PSL1GHT aberto já instalado, `make -f tests/zcull_probe.mk` prepara
o ELF opcional; capture stdout com um carregador homebrew existente. PSL1GHT e PS3
real não estavam disponíveis aqui: esse ELF **não foi compilado nem validado no
console**. `python tests/compare_zcull_probe.py native.log ps3.log` compara valores
por caso, sem igualar épocas dos relógios; saída 2 significa medição ausente ou
lacunas nos contadores. Coincidir nessa sonda finita não certifica fidelidade NV47.

O mesmo ELF opcional aceita `--tile9` para observar clear e draw de profundidade/
stencil com compressão 0/9. Registra um padrão de entrada fixo, hash de 64 KiB e
os primeiros 4096 bytes visíveis à CPU após labels concluídos pela GPU; essas
observações não têm resultado esperado inventado e não usam o comparador de ZCULL.
O [decodificador NV40 do envytools](https://github.com/envytools/envytools/blob/master/nvhw/comp.c)
é referência técnica MIT para stencil separado; sua equivalência ao RSX/NV47 ainda
precisa ser verificada. Essa sonda adicional também não foi compilada/executada.
O modo opcional `--tile7` compara compressão 0/7 e AA 0/3, registrando a memória de
cor inicializada, clear/draw concluídos e os mesmos bytes reais. O RPCS3 usa uma
cópia linear em `C32_2X1` e mantém outra interpretação comentada; isso não comprova
a semântica física do NV47. A sonda do modo 7 não tem resultado esperado inventado
e não foi executada em hardware aqui.

Nenhuma transição para o seletor ou gameplay foi verificado.
Originais e derivados proprietários permanecem fora do Git.
Criação/destruição de mutexes do kernel, waiters em FIFO/prioridade guest, cancelamento
por timeout, recursão e erros de try-lock têm regressões sintéticas. Herança de prioridade
em disputa tem regressões de atualização do doador e retirada com o escalonador
PPU ativo; continua bloqueada sem ele. Condições retomam seu mutex pela mesma fila de waiters.
Disponibilidade de módulo e execução de cada API são verificadas separadamente.
Layouts de atributos/vídeo, quota e backing do mapper, esperas/callbacks e
metadados de boot em disco têm regressões sintéticas; conversões de memória comprimida sem suporte param.
Criação/saída/join de threads PPU, consulta de prioridade e limites SPU também
têm regressões. Esperas Windows conferem o prazo monotônico após o timer do host.
Inicializar recursos não habilita execução SPU ainda não preparada.
Publicação de inicializadores únicos, criação/conexão de eventos, flags SPURS
e registro de callbacks printf têm regressões. Flips preparados aguardam seu
consumo no FIFO; callbacks antecipados e descarte de frames para alcançar a fila
ficam desativados na execução estrita. Paradas fatais dispensam o teardown guest.

**Próxima tarefa:** concluir CRT/construtores originais através das paradas
diagnósticas, ampliar destinos indiretos preparados e auditar serviços alcançados
com regressões reais. Continuar a inicialização original e verificar um frame real do jogo antes de
anunciar suporte a menu ou gameplay. A lista HLE auditada e as barreiras param onde o suporte termina;
completude de produção e ABI ampla continuam sem comprovação. Hooks upstream
por título não provam compatibilidade genérica.

Imagens/overlays SPU dinâmicos precisam de fingerprint, endereço/faixa LS,
revisão de runtime/lifter e identidade de relocação, preparação AOT fora da
execução ativa e invalidação por DMA/escrita de código. Imagens desconhecidas
devem bloquear com diagnóstico útil. M0 não autoriza fallback JIT/intérprete.

## Preparação do firmware original / XMB

A importação PUP registra identidade, entradas com limites conferidos e versão
legível (entrada 0x100). Não verifica assinatura/HMAC Sony, descriptografa,
extrai dev_flash, carrega PRX ou executa VSH. SELF criptografado, ELF legível,
saída AOT, módulo compilado e sessão executável são estados diferentes.

[FIRMWARE_LLE.md](external/ps3recomp/docs/FIRMWARE_LLE.md) documenta
`tools/lift_prx.py`: PRX fornecido pelo usuário **já descriptografado** → imagem
relocada, funções, imports/exports → `ppu_lifter.py --raw --base` → módulo
compilado. O exemplo SPURS não comprova boot da XMB. Essas saídas devem ficar
locais, ignoradas pelo Git e separadas do HLE, com hashes originais, revisão do
firmware, base/relocações e propriedade explícita de NIDs. Não redistribuí-las.

`src/ps3native/firmware.py` valida um PRX já descriptografado, usa as ferramentas
upstream fixadas de relocação/lifting e gera um recibo AOT vinculado por hashes.
Informe a pasta desse recibo em `PS3_NATIVE_FIRMWARE_DIR` na configuração CMake
existente. Apenas as bibliotecas escolhidas fornecem exports; `--additional-library`
compartilha uma única imagem e ciclo de vida. Exports originais ausentes não caem
silenciosamente no HLE. Uma entrada module-start exige preparação explícita com
`--module-start`. Preparação e runtime rejeitam sobreposições e áreas
reservadas de scratch/TLS. Uma fixture PRX própria verifica stack/TOC/TLS, cache,
adulteração de exports e rejeição de fallback. A extração/descriptografia local
usa RPCS3 somente como ferramenta offline; a execução guest usa ps3recomp.
Escritas em bloco e strings invalidam reservas PPU/SPU existentes. Imports SPU
diretos validam ELF e publicam registros COPY/FILL/INFO reais; imports protegidos
continuam bloqueados. A recepção espera eventos reais e retorna registradores r4–r7.

A VSH/XMB também exige extração autenticada do firmware, grafo completo de
módulos e contratos do loader, dev_flash/fontes/ícones, serviços LV2,
usuários/armazenamento/saves, controles, biblioteca e inicialização/retorno
supervisionado de jogos. Essas dependências e a barreira de execução genérica
impedem a XMB hoje. Extração ISO/PKG, DLC/dados instalados e distribuição com
GUI ficam para etapas seguintes; identificar contêiner não significa executá-lo.

## Licenças

Código próprio: [BSD-3-Clause](LICENSE). ps3recomp: MIT, com licenças adicionais,
incluindo o decoder ATRAC LGPL-2.1 habilitado por padrão.
Veja [os créditos de terceiros](THIRD_PARTY_NOTICES.md).
[RPCS3](https://github.com/RPCS3/rpcs3) é referência técnica/comportamental;
sua implementação não é copiada. Forneça originais legítimos próprios; não
distribuímos jogos, firmware, chaves, SDK ou código proprietário gerado.
