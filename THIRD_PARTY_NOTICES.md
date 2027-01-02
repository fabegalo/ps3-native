# Third-party provenance

- **ps3recomp**, by **Ned Heller / sp00nznet**, MIT, is the upstream recompiler
  and runtime: https://github.com/sp00nznet/ps3recomp . Exact revision is in
  `deps.lock.json` and the `external/ps3recomp` gitlink. Its complete license
  remains at `external/ps3recomp/LICENSE`; preserve it with redistributed code.
  The upstream D3D12 pixel test and game-less host glue are compiled directly
  from the submodule; they are not ps3-native implementations. Game-less glue
  only serves the GPU test; PPU/SPU fixtures link the real PPU loader.
- Upstream **ATRAC3plus**, derived from FFmpeg via PPSSPP, is **LGPL-2.1** and
  enabled by upstream default. Source, attribution and license remain in
  `external/ps3recomp/third_party/at3_standalone/`. A source checkout or binary
  is not wholly BSD/MIT. See *LGPL-2.1 obligations* below for release packages.
- ps3recomp also carries **SMAA** (Jorge Jimenez et al., MIT-style, see
  `external/ps3recomp/third_party/smaa/LICENSE.txt`). Its optional FFmpeg media
  path (`PS3RECOMP_FFMPEG_RUNTIME`) is off; ps3-native neither builds nor ships FFmpeg.
- ps3recomp's fused multiply-add fallback (`external/ps3recomp/runtime/ppu/ps3_fma.h`) is
  adapted from **musl libc** (Rich Felker, et al., MIT; notice in the file). Its PSNR helper
  (sp00nz and undecuple, MIT) has its license in `external/ps3recomp/libs/network/psnr/LICENSE`.
- **RPCS3** is a technical/behavioral reference, not a linked dependency.
  PUP layout was checked against its public `rpcs3/Loader/PUP.h` and `PUP.cpp`:
  https://github.com/RPCS3/rpcs3 . No RPCS3 implementation or keys were copied.
  SHA-256 here is content identity, not PUP HMAC/signature verification.
  The public `Emu/Cell/Modules/sysPrxForUser.cpp` was also consulted for the
  two void process-spawn callback registration contracts. The independently
  written patch retains the first callback atomically. The optional official
  portable RPCS3 decrypt tool is local tooling, not a linked/execution dependency;
  no RPCS3 binary, keys, retail ELF or generated retail source is committed.
  Public `cellSpurs.h/.cpp`, `cellVideoOut.h`, `sceNp.cpp/.h` and
  `lv2/sys_mmapper.cpp` were consulted for ABI layouts, enums and API contracts.
  Corrections here are independently written; no RPCS3 implementation is linked.
- Architecture and maintainer-policy references:
  https://github.com/fabegalo/x360-native ,
  https://github.com/fabegalo/ps2-native ,
  https://github.com/fabegalo/xone-native . No other console CPU code is reused.
- PPU and SPU machine-code fixtures are authored in `tests/generate_fixtures.py`.
  No Sony SDK, firmware, game, key, decrypted module or proprietary AOT output
  is included. Local generated output belongs under ignored build/cache roots.

## Desktop launcher

The launcher in `launcher/` uses Qt 6 (Core, Gui, Qml, Quick, Quick Controls 2 and Svg,
plus the image-format plugins), by The Qt Company and contributors, under the LGPL-3.0.
It links Qt dynamically, and the root build skips it when Qt is absent. Qt is not vendored
in the repository. The launcher's own code and artwork are BSD-3-Clause; its visual
identity is shared with the other fabegalo `*-native` launchers. It never imitates the
original XMB.

## Release packages

Packages are built by [GitHub Actions](.github/workflows/ci.yml) from a tagged commit. Besides
own code (sources and the `ps3-native`/`ps3n` executables), a package contains:

| Component | License | Notices in the package |
| --- | --- | --- |
| ps3recomp source export at the pinned commit, with the hash-locked patches applied | MIT, plus the licenses of its `third_party/` code (ATRAC3plus LGPL-2.1, SMAA) | `external/ps3recomp/LICENSE`, `external/ps3recomp/third_party/*/`; `external/ps3recomp-source.json` lists every file with SHA-256 |
| Qt 6.12.1 libraries and plugins | LGPL-3.0, with third-party code under the licenses in its `LICENSES/` | `licenses/Qt/<module>/` (license texts and `ATTRIBUTIONS.txt`); `licenses/Qt/SOURCES.txt` lists the exact source archives and SHA-256 |
| Python embeddable distribution (Windows) | PSF License 2.0 and the licenses of its bundled libraries | `licenses/Python/LICENSE.txt` |
| CMake 4.5.2 (all platforms) | BSD-3-Clause and its bundled libraries | `licenses/CMake/` |
| Ninja (Windows) | Apache-2.0 | `licenses/Ninja/LICENSE.txt` |
| LLVM Clang and LLD (Windows) | Apache-2.0 WITH LLVM-exception | `licenses/LLVM.txt` |
| Microsoft Visual C++ runtime DLLs (Windows) | Visual Studio redistribution terms | `licenses/Microsoft/Redist.txt` |

Tool archives come from their official releases, checked against the SHA-256 pins in
[deps.lock.json](deps.lock.json). Packages do not contain the Microsoft C++ Build Tools
or the Windows SDK. The launcher offers the Microsoft installer when required.

Packages never contain games, firmware (PUP), decrypted or encrypted modules (SELF, SPRX,
PRX, ELF), keys, PARAM.SFO, trophy packages, saves, `dev_hdd0`/`dev_flash` trees, caches or
AOT translations of commercial software. `scripts/verify_package.py` refuses them by name,
folder and file signature. Title profiles (`src/ps3native/profiles/*.json`) hold only
SHA-256 identities, offsets, load addresses and translation options of validated titles.
Their few `literal` SPU stubs are small project-written save/restore routines, not original
bytes.

### LGPL-2.1 obligations (ATRAC3plus)

Audit for `v0.1.0-preview.1`:

- **What is LGPL:** only `external/ps3recomp/third_party/at3_standalone/` (FFmpeg's ATRAC3plus
  decoder via PPSSPP). With upstream's default `PS3RECOMP_ATRAC_LGPL=ON`, it is compiled
  into the static `ps3recomp_runtime` library and linked into each title's native module.
- **No prebuilt LGPL binary is distributed.** Packages ship the decoder as **source**, with
  its `COPYING.LGPLv2.1`, README and attributions, inside the full ps3recomp export. Every native
  module containing it is compiled and linked **on the user's computer** from those sources
  by the packaged CMake project. Users can therefore modify the decoder and relink at any
  time: edit the sources and prepare the title again.
- The launcher, `ps3n` and the packaged tools contain no LGPL-2.1 code.
- The upstream switch `-DPS3RECOMP_ATRAC_LGPL=OFF` builds a stub decoder instead; titles
  then receive ATRAC errors. It is not the default, because the validated titles use ATRAC.
- If a future release ships a prebuilt native module, it must also carry or offer the
  corresponding LGPL sources and the object files or other means needed to relink it.

### Generated output

Native modules, translations, relocated images and logs created by preparing a title derive
from the user's own content. The project licenses grant no right to distribute those originals
or their derivatives.
