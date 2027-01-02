# ps3-native

[English](README.md) · [Tutorial](https://fabegalo.github.io/native-projects/pt-br/tutorials/#ps3-native) · [Downloads](https://github.com/fabegalo/ps3-native/releases)

Recompile jogos originais de PlayStation 3 para PC com os recompiladores de PPU e SPU e os gráficos RSX do [ps3recomp](https://github.com/sp00nznet/ps3recomp), de Ned Heller / sp00nznet.

<p align="center">
  <img src="docs/assets/ascension.png" alt="God of War: Ascension na muralha" width="49%" />
  <img src="docs/assets/ascension-combo.png" alt="Combate na prisão" width="49%" />
</p>

*God of War: Ascension em execução no Windows x64 com D3D12. A velocidade ainda varia durante o combate.*

## Estado atual

Prévia técnica. A preparação aceita somente revisões verificadas. O boot completo do VSH/XMB, a fidelidade do áudio e as campanhas completas ainda aguardam validação.

## Download e instalação

Use Windows 10 ou 11 x64, GPU com D3D12, saída de áudio e pelo menos 20 GiB livres. Extraia o pacote e abra **ps3-native.exe**. Se faltarem ferramentas, **Preparar** oferece baixar e validar o instalador da Microsoft e seleciona MSVC e o SDK do Windows. Confirme a licença e a permissão de administrador. O aplicativo verifica os componentes antes de retomar.

1. Adicione seu `PS3UPDAT.PUP` 4.93 em **Firmware** e importe a pasta do jogo.
2. Nos detalhes do jogo, selecione seus módulos já descriptografados e clique em **Preparar**. A primeira compilação pode levar dezenas de minutos.
3. Em **Controles**, configure a vibração e o magnetômetro. Conecte um controle XInput por USB e selecione **Jogar**.

Use somente arquivos que você tem autorização para usar. O projeto não inclui jogos, firmware do console ou chaves.

<details>
<summary>Requisitos e arquivos</summary>

### Requisitos

- Windows 10 ou 11 x64, GPU com Direct3D 12 e um dispositivo de saída de áudio.
- Para **preparar** um título (uma vez por revisão): o
  [Microsoft C++ Build Tools](https://visualstudio.microsoft.com/visual-cpp-build-tools/) 2022
  ou mais recente, com o SDK do Windows. O pacote inclui o Clang 23.1.7, Python, CMake e Ninja.
- Reserve **pelo menos 20 GiB livres** para uma preparação.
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

</details>

<details>
<summary>Limites, saves e solução de problemas</summary>

### Validado com este pacote

Testado em 10/12/2026 no Windows 11 x64 (16 threads, NVIDIA RTX 4070): o zip para Windows x64 foi
extraído fora da árvore de código-fonte e usado com uma pasta de dados própria, vazia.

| Título | Revisão | Resultado |
| --- | --- | --- |
| Angry Birds Trilogy | BLUS31054 01.00 | Primeira preparação: 25 minutos. Boot, logos, tela inicial e menus; vídeo de introdução; Classic 1-1 concluída (28.220 pontos; duas tentativas anteriores falharam pelas regras do próprio jogo); Classic 1-2 carregada; depois de reiniciar, o save ofereceu *Continue Classic 1-2*; 2 de 51 troféus offline desbloqueados |
| God of War I (God of War Collection) | BCUS98229 01.00 | Primeira preparação: 19 minutos (a etapa PPU foi reaproveitada de uma tentativa anterior). Menus, escolha de dificuldade, cinemática de abertura em MPEG-2, combate controlável na primeira fase (ataques, movimento, morte e reinício no checkpoint), superfícies MSAA 2× nativas, áudio estéreo vindo do sys_audio original. **Cerca de 3 FPS** em combate (mediana de amostras de um segundo durante 90 s; mínimas de 1 FPS) |

- Compilador: clang-cl do LLVM 22.1.8 no `PATH`, com o MSVC e o Windows SDK do Build Tools 2022.
  Esse foi o ambiente da medição original. As novas compilações para Windows usam LLVM 23.1.7.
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
- Ascension requer o ELF correspondente do VSH e a árvore original de `dev_flash` na pasta de módulos. Para escolher a classe virtual offline, use `settings set appliance_profile cex-br-13-6` ou passe `--appliance-profile cex-br-13-6` a `play`. Para desfazer a escolha, use `settings set appliance_profile off`. A luta de abertura roda e responde ao controle a cerca de 8 FPS; o restante do gameplay segue sem comprovação. El Chavo ainda não tem perfil.
- Sem tela cheia. A entrada é um controle XInput por USB; não há entrada por teclado nos jogos preparados, e
  controles físicos não foram revalidados nesta versão (a validação usou o controle virtual do runtime).
- Binários sem assinatura. A verificação de atualização só avisa; baixe e substitua a pasta você mesmo.

### Solução de problemas

| Sintoma | O que fazer |
| --- | --- |
| *Não suportado* depois de importar | Só as revisões em [validado com este pacote](#validado-com-este-pacote) têm perfil |
| Uma lista de módulos faltando | Coloque os módulos descriptografados listados (com o SHA-256 correspondente) na sua pasta de módulos e prepare de novo |
| *This profile was verified with another PS3UPDAT.PUP* | Use o `PS3UPDAT.PUP` 4.93 oficial |
| *CMake / clang-cl / MSVC* ausente | Extraia o pacote completo e use **Preparar** para configurar os componentes da Microsoft |
| *Configuring/Compiling the native module failed* | Abra o `configure.log` ou `compile.log` indicado na mensagem (pasta de dados, `builds/`). Use caminhos curtos e deixe 20 GiB livres |
| Taxa de quadros muito baixa | Esperado para o God of War I nesta prévia; feche outros programas pesados de GPU ou CPU |
| O antivírus remove o `ps3-native-module.exe` | Ele é compilado no seu PC, em `builds\` dentro da pasta de dados; libere essa pasta |

Os logs das sessões ficam na pasta `session/` dentro da pasta de dados. Eles derivam dos seus jogos; não os publique. Os shaders compilados ficam ao lado, em `shaders-d3d12.bin`, para as próximas sessões engasgarem menos; vale a mesma regra, e o arquivo pode ser apagado.

</details>

<details>
<summary>Compilar e testar</summary>

Para compilar o projeto, use Git, Ninja e Python 3.11+. Os comandos abaixo verificam o CMake e o CTest 4.5.2 em uma pasta privada. No Windows, abra um terminal de desenvolvedor x64 com MSVC e Windows SDK. O CMake obtém e verifica o Clang 23.1.7. No Linux e no macOS, instale Clang com C++20 e os arquivos de desenvolvimento do SDL2.

```sh
git clone --recurse-submodules https://github.com/fabegalo/ps3-native.git
cd ps3-native
cmake_bin=$(python3 src/ps3native/build_tools.py) && export PATH="$cmake_bin:$PATH"
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
cmake --build build --parallel 3
ctest --test-dir build --output-on-failure
```

No Windows, substitua o comando de configuração por:

```powershell
$cmakeBin = python src/ps3native/build_tools.py
if ($LASTEXITCODE) { throw "CMake setup failed" }
$env:PATH = "$cmakeBin;$env:PATH"
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
```

Em checkouts existentes, execute `git submodule update --init`. O CMake verifica a revisão da dependência e aplica os patches fixados. Para compilar o launcher com Qt 6.12.1 (macOS 14.4 ou posterior no Mac), execute `python scripts/bootstrap_qt.py windows-x64 --root .local/qt --cache .local/release-cache` com a plataforma de destino. Adicione `-DPS3_NATIVE_LAUNCHER=ON -DCMAKE_PREFIX_PATH=<QT_PREFIX>` ao CMake usando o caminho indicado. No Windows ARM64, inclua também `-DQT_HOST_PATH=<QT_HOST>`. O `scripts/package.py` monta um pacote e o `tests/package_smoke.py` o testa como instalação limpa.

</details>

Código próprio: [BSD-3-Clause](LICENSE). ps3recomp: MIT e licenças das dependências, incluindo seu decodificador ATRAC padrão LGPL-2.1; veja os [avisos de terceiros](THIRD_PARTY_NOTICES.md). O [RPCS3](https://github.com/RPCS3/rpcs3) é uma referência técnica; sua implementação GPL não é copiada para este projeto. Não são distribuídos jogos, firmware, chaves, SDKs proprietários ou código proprietário gerado.
