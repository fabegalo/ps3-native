<div align="center">
  <img src="docs/assets/ps3-native-banner.png" alt="ps3-native project concept artwork; not a gameplay screenshot" width="100%" />

# ps3-native

**Run original PlayStation 3 software through native ahead-of-time recompilation.**

[![CI](https://img.shields.io/github/actions/workflow/status/fabegalo/ps3-native/ci.yml?branch=main&label=CI)](https://github.com/fabegalo/ps3-native/actions/workflows/ci.yml)
[![Evidence: Windows x64](https://img.shields.io/badge/evidence-Windows%20x64-107c10)](#current-status)
[![Experimental](https://img.shields.io/badge/status-experimental-orange)](#current-status)
[![License](https://img.shields.io/badge/license-BSD--3--Clause-blue)](LICENSE)

[English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Download](#download-and-install) · [Build](#build-and-check) · [Usage](#command-contracts)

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
| **God of War** | God of War I: original menus, difficulty selection, the MPEG-2 opening cinematic through AOT SPU decoding, and controllable first-level gameplay (attacks, movement, combat, the in-game tutorial video with its multichannel audio) in the normal RSX profile with native two-sample MSAA and Type A multichannel downmix | Frame rate (~4.5 FPS in first-level gameplay, 1% low 2.4 FPS). Selector: unknown ZCULL statistics |
| **God of War: Ascension** | Development session with original PAF and virtual input reached the prison sequence and inventory with standard RSX/SPURS synchronization | Severe image artifacts, low frame rate and unverified character control |
| **El Chavo** | Original intro, six SPU workers, streamed AOT jobs and original registry creation in virtual flash | PAF initialization reaches the AIM PS Code query; original save indicator, menu and gameplay |
| **Original VSH/XMB** | Partial original firmware execution through AOT | Complete boot, navigation and system/game return |
| **Runtime and platforms** | Windows x64, real D3D12 GPU execution and local Release regressions; Linux x64 (Ubuntu 26.04 under WSL, Clang 21) builds, passes its CTest suite and runs the production runner fixture | Game evidence on Linux; macOS, ARM64 and Steam Deck runtime evidence; native SAVE and trophy backends outside Windows |

These results apply to the tested revision and prepared modules. They do not certify the entire game. Physical-controller input and audible output were not revalidated in this session.

The upstream revision is pinned to [`e85647a`](deps.lock.json), with hash-verified [versioned patches](patches/ps3recomp). CI builds Windows, Linux and macOS; passing a build is separate from gameplay evidence.

## Download and install

Packages are published on [GitHub Releases](https://github.com/fabegalo/ps3-native/releases).
`v0.1.0-preview.1` is a **preview pre-release**: expect missing features, failures and low performance.
No clone, IDE or programming knowledge is needed.

| Package | Status in v0.1.0-preview.1 |
| --- | --- |
| `ps3-native-<version>-windows-x64.zip` | Published. Built and tested by CI; launcher, preparation and sessions validated with original software from the extracted package on the maintainer's PC ([validated with this package](#validated-with-this-package)) |
| `ps3-native-<version>-windows-arm64.zip` | CI candidate, **not published**: never run on ARM64 hardware |
| `…-linux-x64.tar.gz`, `…-linux-arm64.tar.gz`, `…-macos-x64.zip`, `…-macos-arm64.zip` | CI candidates, **not published**: the D3D12 renderer and the save/trophy backends are validated on Windows only |

A package is built from the version tag only after its Release build, every test, the package
content verification and a clean-install smoke pass in CI. In the smoke, the packaged tools translate, compile, bind and run the project's own PPU/SPU fixture. The release page shows each
archive's SHA-256 beside it, and `package-manifest.json` inside the package records its version,
platform, source commit and files.

1. Download the Windows zip and check it in PowerShell:
   `(Get-FileHash .\ps3-native-0.1.0-preview.1-windows-x64.zip -Algorithm SHA256).Hash`
   must equal the SHA-256 that the release page shows beside the archive.
2. Extract it to a short path you own, for example `C:\Games\ps3-native`. The package folder is
   only read. Your data lives in `%LOCALAPPDATA%\ps3-native` (or `PS3_NATIVE_DATA_DIR`), so
   a newer version can replace the package folder at any time.
3. Run `ps3-native.exe`. The binaries are not code-signed, so Windows SmartScreen may ask you
   to confirm (*More info → Run anyway*). `ps3n.exe` is the same functionality from the command line.

### Requirements

- Windows 10 or 11 x64, a Direct3D 12 GPU and an audio output device.
- To **prepare** a title (once per title revision): the free
  [Microsoft C++ Build Tools](https://visualstudio.microsoft.com/visual-cpp-build-tools/) 2022
  or newer with *Desktop development with C++* and *C++ Clang tools for Windows*. Microsoft's
  headers and libraries cannot be redistributed. Python, CMake and Ninja come with the package.
  **Diagnostics** shows what is found and what is missing.
- Disk: about 140 MB for the package, plus **at least 20 GiB free** for a preparation. The
  first preparation of a title translates and compiles everything; on a 16-thread PC it took
  20 to 25 minutes per title. Both prepared titles then kept 1.2 GB in the data folder.

### Firmware and decrypted modules

ps3-native runs only your own original software. It does **not** decrypt, sign, patch or
bypass any protection, and it contains no keys.

- **Firmware:** the official `PS3UPDAT.PUP` 4.93. Add it on the **Firmware** page. It is identified by
  SHA-256 and is never executed.
- **Game:** the disc or HDD folder (`PS3_GAME/` with `PARAM.SFO` and `USRDIR/`) from your own copy.
  It is identified by the SHA-256 of its original boot SELF, so other revisions are refused.
- **Decrypted modules:** each title's profile lists the exact modules it needs, by file name and
  SHA-256. These are the game executable as an ELF (for example `EBOOT.elf` or `GOW1.elf`) and the
  firmware SPRX modules as PRX ELF (`libsre.prx`, `sys_audio.prx`…), plus a few encrypted
  originals used only as identity (`sys_audio.sprx`). Produce them yourself from your own console
  and software, then put them in one folder of your choice. File names do not matter; content
  does. When something is missing, the launcher lists the file names and hashes.

### First steps

1. **Firmware** page: add `PS3UPDAT.PUP`.
2. **Import**: add the game folder. A title with a verified profile shows as *ready to prepare*;
   anything else shows as *not supported* and is not prepared.
3. In the game's details, choose your decrypted-modules folder, then **Prepare**. The stages are
   original verification, module identification, PPU AOT, firmware-module AOT, SPU AOT,
   configuration, native compilation and binding. Progress is shown, the job can be
   cancelled, and unchanged stages are reused.
4. On **Controls**, choose controller vibration and the magnetometer (on or off). The runtime never
   invents these console settings, so the first session waits for that choice.
5. Connect an XInput controller over USB, then **Play**. Prepared games are strict builds: the
   keyboard is **not** a controller, and a controller is identified by its USB vendor, product
   and port.

### Validated with this package

Tested on 2026-12-10 on Windows 11 x64 (16 threads, NVIDIA RTX 4070): the Windows x64 zip was
extracted outside the source tree and used with its own empty data folder.

| Title | Revision | Result |
| --- | --- | --- |
| Angry Birds Trilogy | BLUS31054 01.00 | First preparation: 25 minutes. Boot, logos, title and menus; intro video; Classic 1-1 completed (28,220 points; two earlier attempts failed by the game's own rules); Classic 1-2 loaded; after a restart the save offered *Continue Classic 1-2*; 2 of 51 offline trophies unlocked |
| God of War I (God of War Collection) | BCUS98229 01.00 | First preparation: 19 minutes (the PPU stage was reused from an earlier attempt). Menus, difficulty selection, the MPEG-2 opening cinematic, controllable first-level combat (attacks, movement, death and checkpoint restart), native 2× MSAA surfaces, stereo audio from the original sys_audio. **About 3 FPS** in combat (median of one-second samples over 90 s; lows of 1 FPS) |

- Compiler: clang-cl from LLVM 22.1.8 on `PATH`, with the MSVC and Windows SDK of Build Tools 2022.
  The Clang that the Build Tools installer bundles was not tested for this release.
- Input came from the runtime's virtual controller, and screenshots from its own backbuffer readback.
  A physical controller was not tested. Audio was checked in the session log (the original
  sys_audio delivered non-zero PCM to the host output), not by ear.
- In this run God of War I chose stereo output without a downmixer, so the Type A multichannel
  fold was covered only by its unit test.
- This package did not test God of War: Ascension, El Chavo, God of War II or the Collection selector.

### Graphics, audio and performance

- RSX through Direct3D 12 in the normal profile. NV47 two-sample surfaces render as native 2× MSAA, with ZCULL.
  There is no resolution scaling and no fullscreen yet. *Graphics* toggles vsync.
- Audio: stereo output. When a game selects the Type A downmixer, multichannel lanes are folded
  to stereo with the formula of sys_audio 4.93. *Audio* sets the host buffer (10–500 ms).
- Measured on the maintainer's PC (16 threads, NVIDIA RTX 4070). Angry Birds Trilogy is interactive. **God of War I runs at about
  3 to 4.5 FPS in first-level gameplay**, far below the original 30 FPS: 4.5 FPS average (1% low 2.4) in a
  frame-timed development run, and a median of 3 FPS from the window's counter with the release package.

### Saves and trophies

Saves are kept by the native save service under `state/dev_hdd0/.native-savedata/<user>` in the
data folder. They are bound to the local user and are not console-format saves (no PARAM.SFO or
PFD), so they cannot be copied to a PS3. *Saves* lists, exports (zip) and imports them; an imported save keeps the replaced one under
`state/save-backups`. Trophies are **local and offline only**: no PSN connection exists, and
*Trophies* shows each title's progress. Updating ps3-native never touches the data folder.

### Known limitations

- Windows x64 only. Two revisions have gameplay profiles. Development builds also include a diagnostic profile for BCUS98232 01.00.
- The original VSH/XMB boot is **incomplete**. The launcher is a PC manager, not an XMB.
- God of War I is far from full speed. The God of War Collection selector and God of War II are not supported.
- Ascension needs the matching VSH ELF and original `dev_flash` tree in the modules folder. To opt into its offline virtual device class, use `settings set appliance_profile cex-br-13-6` or pass `--appliance-profile cex-br-13-6` to `play`. Use `settings set appliance_profile off` to clear the choice. Gameplay remains unverified. El Chavo has no profile.
- No fullscreen. Input is one USB XInput controller; there is no keyboard input in prepared games, and
  physical controllers were not revalidated for this release (validation used the runtime's virtual controller).
- Unsigned binaries; the update check only notifies (download and replace the folder yourself).

### Troubleshooting

| Symptom | What to do |
| --- | --- |
| *Not supported* after import | Only the revisions in [validated with this package](#validated-with-this-package) have profiles |
| A list of missing modules | Put the listed decrypted modules (matching SHA-256) in your modules folder and prepare again |
| *This profile was verified with another PS3UPDAT.PUP* | Use the official 4.93 `PS3UPDAT.PUP` |
| *CMake / clang-cl / MSVC not found* in Diagnostics | Install the Build Tools with the Clang component, then check again |
| *Configuring/Compiling the native module failed* | Open the `configure.log`/`compile.log` named in the message (data folder, `builds/`). Keep the paths short, and keep 20 GiB free |
| Very low frame rate | Expected for God of War I in this preview; close other GPU/CPU-heavy programs |
| Antivirus removes `ps3-native-module.exe` | It is compiled on your PC in the data folder's `builds\`; allow that folder |

Logs from a session are kept in the data folder's `session/` folder. They derive from your games, so do not publish them.

### Licenses and attributions

Own code and the launcher are BSD-3-Clause ([LICENSE](LICENSE)). ps3recomp is MIT, by Ned Heller /
sp00nznet. Its ATRAC3plus decoder is LGPL-2.1, shipped as source and compiled on your computer,
so it can always be relinked. Qt 6.8 is LGPL-3.0, dynamically linked, with the sources listed in
`licenses/Qt/SOURCES.txt`. Python (PSF), CMake (BSD-3-Clause), Ninja (Apache-2.0) and the
Microsoft C++ runtime are also included. See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). No game,
firmware, key, module, save or AOT translation is distributed. PlayStation is a trademark of
Sony Interactive Entertainment; this project is not affiliated with Sony.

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

Existing checkouts should run `git submodule update --init`. CMake verifies the dependency pin and applies the locked patches. Add `-DPS3_NATIVE_LAUNCHER=ON -DCMAKE_PREFIX_PATH=<Qt 6.8 prefix>` to build the Qt launcher; `scripts/package.py` stages a package and `tests/package_smoke.py` checks it as a clean install.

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
