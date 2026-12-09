<div align="center">

# ps3-native

**Run original PlayStation 3 software through native ahead-of-time recompilation.**

[![CI](https://img.shields.io/github/actions/workflow/status/fabegalo/ps3-native/ci.yml?branch=main&label=CI)](https://github.com/fabegalo/ps3-native/actions/workflows/ci.yml)
[![Evidence: Windows x64](https://img.shields.io/badge/evidence-Windows%20x64-107c10)](#current-status)
[![Experimental](https://img.shields.io/badge/status-experimental-orange)](#current-status)
[![License](https://img.shields.io/badge/license-BSD--3--Clause-blue)](LICENSE)

[English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Build](#build-and-check) · [Usage](#command-contracts)

</div>

> **Experimental, with gameplay demonstrated locally.** Angry Birds Trilogy completed Classic 1-1 and loaded 1-2. Compatibility with other titles and complete original VSH/XMB boot remain in development.

## See it running

![Angry Birds Trilogy running in ps3-native: Classic 1-1 LEVEL CLEARED with 29,850 points](docs/assets/angry-birds-trilogy-level-cleared.png)

<sub>Real local GPU capture, Windows x64, NVIDIA RTX 4070, RSX/D3D12. Angry Birds Trilogy BLUS31054 01.00: aiming, launches, collisions, scoring and the original level-completion screen, using a virtual controller. Game imagery belongs to its respective owners.</sub>

## What is ps3-native?

ps3-native translates original **PPU/SPU code ahead of time (AOT)** and executes compiled native modules with the compatibility runtime, LV2/HLE services and RSX graphics from [ps3recomp](https://github.com/sp00nznet/ps3recomp), by **Ned Heller / sp00nznet**. Guest execution has no JIT or instruction-interpreter fallback.

It follows the seven shared boundaries of [x360-native](https://github.com/fabegalo/x360-native), [ps2-native](https://github.com/fabegalo/ps2-native) and [xone-native](https://github.com/fabegalo/xone-native). The original **VSH/XMB → game → VSH/XMB** lifecycle remains the goal; the management launcher handles content and preparation.

## Current status

| Target | Demonstrated locally | Still pending |
| --- | --- | --- |
| **Angry Birds Trilogy** | Title/menu, Classic 1-1 completed with **29,850 points**, save writes, offline trophy progress and Classic 1-2 loaded | Full campaign, broad compatibility and audio fidelity validation |
| **God of War** | God of War I: original menus, difficulty selection, the MPEG-2 opening cinematic through AOT SPU decoding, and controllable first-level gameplay (attacks, movement, combat, the in-game tutorial video with its multichannel audio) until the 600-second limit of an isolated native-MSAA experiment | Type A downmix of multichannel audio (original fold not routed); RSX sample calibration for the normal profile. Selector: unknown ZCULL statistics |
| **God of War: Ascension** | Original setup, PAF/audio service, save commit/reload, menus and new-game loading with virtual input/appliance class; experimental RSX/SPURS coordination | Normal-profile synchronization; remaining AOT/RSX blockers and visible gameplay |
| **El Chavo** | Original intro, six SPU workers, streamed AOT jobs and original registry creation in virtual flash | PAF initialization reaches the AIM PS Code query; original save indicator, menu and gameplay |
| **Original VSH/XMB** | Partial original firmware execution through AOT | Complete boot, navigation and system/game return |
| **Runtime and platforms** | Windows x64, real D3D12 GPU execution and local Release regressions; Linux x64 (Ubuntu 26.04 under WSL, Clang 21) builds, passes its CTest suite and runs the production runner fixture | Game evidence on Linux; macOS, ARM64 and Steam Deck runtime evidence; native SAVE and trophy backends outside Windows |

These results apply to the tested revision and prepared modules. They do not certify the entire game. Physical-controller input and audible output were not revalidated in this session.

The upstream revision is pinned to [`e85647a`](deps.lock.json), with hash-verified [versioned patches](patches/ps3recomp). CI builds Windows, Linux and macOS; passing a build is separate from gameplay evidence.

## Build and check

Requirements: **Git, CMake 3.25+, Ninja, Python 3.11+ and Clang/C++20**. Linux and macOS also need SDL2 development files. On Windows, use an x64 developer prompt with **clang-cl**, MSVC headers/libraries and the Windows SDK.

```sh
git clone --recurse-submodules https://github.com/fabegalo/ps3-native.git
cd ps3-native
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
cmake --build build --parallel 3
ctest --test-dir build --output-on-failure
```

On Windows, replace the configure command with:

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang-cl -DCMAKE_CXX_COMPILER=clang-cl
```

Existing checkouts should run `git submodule update --init`. CMake verifies the dependency pin and applies the locked patches. The launcher currently runs from the source tree; there is no packaged end-user release.

## Command contracts

Keep your own firmware and games locally, for example:

```text
firmware/PS3UPDAT.PUP
content/games/<title>/PS3_GAME/
```

Both directories are ignored by Git. Originals can also stay on another drive; import references their existing paths without copying game trees.

```sh
python src/ps3native/cli.py inspect "content/games/<title>/PS3_GAME"
python src/ps3native/cli.py import "firmware/PS3UPDAT.PUP"
python src/ps3native/cli.py prepare --help
python src/ps3native/cli.py run --help
```

`inspect` inventories content; `import` records it in the local catalog. `prepare` generates AOT artifacts, and `run` requires a compiled native module bound to the exact input hashes. Games also need their original firmware dependencies prepared locally. Importing a game or generating code alone does not make it runnable; unsupported operations stop explicitly. The `system` command does not yet launch a complete XMB.

When binding a native module, `prepare --bind-native --dev-flash <extracted-firmware-directory>` also binds the firmware files by hash and mounts them read-only at `/dev_flash`.

`run --appliance-profile cex-br-13-6` explicitly supplies an offline virtual PS Code class for original system clients. It is a declared device configuration, not a physical-console identity; IDPS, OpenPSID and authentication remain unsupported.

## Contributing and license

See [AGENTS.md](AGENTS.md) for architecture and validation rules. Fix shared components with reusable regressions, preserve local originals and saves, and distinguish fixtures, GPU tests, original boot and gameplay evidence.

Own code: [BSD-3-Clause](LICENSE). ps3recomp: MIT plus bundled third-party licenses, including its default LGPL-2.1 ATRAC decoder; see [third-party notices](THIRD_PARTY_NOTICES.md). [RPCS3](https://github.com/RPCS3/rpcs3) is a technical reference; its GPL implementation is not copied into this project. No games, firmware, keys, proprietary SDKs or proprietary generated code are distributed.
