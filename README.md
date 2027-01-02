# ps3-native

[Português (Brasil)](README.pt-BR.md) · [Setup guide](https://fabegalo.github.io/native-projects/tutorials/#ps3-native) · [Downloads](https://github.com/fabegalo/ps3-native/releases)

Compile original PlayStation 3 games for PC using the PPU and SPU recompilers and RSX graphics from [ps3recomp](https://github.com/sp00nznet/ps3recomp) by Ned Heller / sp00nznet.

<p align="center">
  <img src="docs/assets/ascension.png" alt="God of War: Ascension on the ramparts" width="49%" />
  <img src="docs/assets/ascension-combo.png" alt="Prison combat" width="49%" />
</p>

*God of War: Ascension running on Windows x64 with D3D12. Speed still varies during combat.*

## Current status

Technical preview. Only verified title revisions can be prepared. The original XMB runs only as a development diagnostic; audio fidelity and complete campaigns remain unverified.

## Download and install

Use Windows 10 or 11 x64, a D3D12 GPU, audio output and at least 20 GiB of free space. Extract the package and open **ps3-native.exe**. If tools are missing, **Prepare** offers to download and verify Microsoft’s installer and selects MSVC and the Windows SDK. Confirm the license and administrator prompt. The launcher checks the tools again before resuming.

1. Add your `PS3UPDAT.PUP` 4.93 under **Firmware** and import the game folder.
2. Select your own decrypted modules in the game details and choose **Prepare**. The first build can take tens of minutes.
3. Set vibration and magnetometer preferences under **Controls**, connect a USB XInput controller and select **Play**.

Use only files you have permission to use. Games, console firmware and keys are not included.

<details>
<summary>Requirements and files</summary>

### Requirements

- Windows 10 or 11 x64, a Direct3D 12 GPU and an audio output device.
- To **prepare** a title (once per title revision): the free
  [Microsoft C++ Build Tools](https://visualstudio.microsoft.com/visual-cpp-build-tools/) 2022
  or newer with the Windows SDK. The package includes Clang 23.1.7, Python, CMake and Ninja.
- Allow **at least 20 GiB free** for a preparation. The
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

</details>

<details>
<summary>Limitations, saves and troubleshooting</summary>

### Validated with this package

Tested on 2026-12-10 on Windows 11 x64 (16 threads, NVIDIA RTX 4070): the Windows x64 zip was
extracted outside the source tree and used with its own empty data folder.

| Title | Revision | Result |
| --- | --- | --- |
| Angry Birds Trilogy | BLUS31054 01.00 | First preparation: 25 minutes. Boot, logos, title and menus; intro video; Classic 1-1 completed (28,220 points; two earlier attempts failed by the game's own rules); Classic 1-2 loaded; after a restart the save offered *Continue Classic 1-2*; 2 of 51 offline trophies unlocked |
| God of War I (God of War Collection) | BCUS98229 01.00 | First preparation: 19 minutes (the PPU stage was reused from an earlier attempt). Menus, difficulty selection, the MPEG-2 opening cinematic, controllable first-level combat (attacks, movement, death and checkpoint restart), native 2× MSAA surfaces, stereo audio from the original sys_audio. **About 3 FPS** in combat (median of one-second samples over 90 s; lows of 1 FPS) |

- Compiler: clang-cl from LLVM 22.1.8 on `PATH`, with the MSVC and Windows SDK of Build Tools 2022.
  This was the original measurement environment. New Windows builds use LLVM 23.1.7.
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
- The original 4.93 VSH/XMB is a **development diagnostic**. In a checkout with the VSH and its plugins prepared, `run --interactive` reaches the XMB categories, lists and settings. Releases do not prepare it, and it does not start titles. The launcher is a PC manager, not an XMB.
- God of War I is far from full speed. The God of War Collection selector and God of War II are not supported.
- Ascension needs the matching VSH ELF and original `dev_flash` tree in the modules folder. Enable **Settings → Offline console profile** or pass `--appliance-profile cex-br-13-6` to `play` for one session. The opening fight runs and answers the controller at about 8 FPS; later gameplay remains unverified. El Chavo has no profile.
- No fullscreen. Input is one USB XInput controller; there is no keyboard input in prepared games, and
  physical controllers were not revalidated for this release (validation used the runtime's virtual controller).
- Unsigned binaries; the update check only notifies (download and replace the folder yourself).

### Troubleshooting

| Symptom | What to do |
| --- | --- |
| *Not supported* after import | Only the revisions in [validated with this package](#validated-with-this-package) have profiles |
| A list of missing modules | Put the listed decrypted modules (matching SHA-256) in your modules folder and prepare again |
| *This profile was verified with another PS3UPDAT.PUP* | Use the official 4.93 `PS3UPDAT.PUP` |
| *CMake / clang-cl / MSVC not found* in Diagnostics | Extract the complete package and use **Prepare** to configure Microsoft components |
| *Configuring/Compiling the native module failed* | Open the `configure.log`/`compile.log` named in the message (data folder, `builds/`). Keep the paths short, and keep 20 GiB free |
| Very low frame rate | Expected for God of War I in this preview; close other GPU/CPU-heavy programs |
| Antivirus removes `ps3-native-module.exe` | It is compiled on your PC in the data folder's `builds\`; allow that folder |

Logs from a session are kept in the data folder's `session/` folder. They derive from your games, so do not publish them. Compiled shaders are kept beside it in `shaders-d3d12.bin` so later sessions stutter less; the same applies, and you may delete it.

</details>

<details>
<summary>Build and test</summary>

To build from source, use Git, Ninja and Python 3.11+. The setup below verifies CMake and CTest 4.5.2 in a private directory. On Windows, open an x64 developer prompt with MSVC and the Windows SDK. CMake fetches and verifies Clang 23.1.7. On Linux and macOS, install Clang with C++20 and SDL2 development files.

```sh
git clone --recurse-submodules https://github.com/fabegalo/ps3-native.git
cd ps3-native
cmake_bin=$(python3 src/ps3native/build_tools.py) && export PATH="$cmake_bin:$PATH"
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
cmake --build build --parallel 3
ctest --test-dir build --output-on-failure
```

On Windows, replace the configure command with:

```powershell
$cmakeBin = python src/ps3native/build_tools.py
if ($LASTEXITCODE) { throw "CMake setup failed" }
$env:PATH = "$cmakeBin;$env:PATH"
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
```

Existing checkouts should run `git submodule update --init`. CMake verifies the dependency pin and applies the locked patches. To build the launcher with Qt 6.12.1 (macOS 14.4 or later on Mac), run `python scripts/bootstrap_qt.py windows-x64 --root .local/qt --cache .local/release-cache` with your target platform. Add `-DPS3_NATIVE_LAUNCHER=ON -DCMAKE_PREFIX_PATH=<QT_PREFIX>` to CMake using the printed path. On Windows ARM64 also pass `-DQT_HOST_PATH=<QT_HOST>`. `scripts/package.py` stages a package and `tests/package_smoke.py` checks it as a clean install.

</details>

Own code: [BSD-3-Clause](LICENSE). ps3recomp: MIT plus bundled third-party licenses, including its default LGPL-2.1 ATRAC decoder; see [third-party notices](THIRD_PARTY_NOTICES.md). [RPCS3](https://github.com/RPCS3/rpcs3) is a technical reference; its GPL implementation is not copied into this project. No games, firmware, keys, proprietary SDKs or proprietary generated code are distributed.
