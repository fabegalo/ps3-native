<div align="center">

<img src="docs/assets/ps3-native-banner.png" alt="ps3-native concept artwork depicting CELL, SPUs, RSX and native PC execution; not a gameplay screenshot" width="100%" />

# ps3-native

**An open research project for native ahead-of-time recompilation of PlayStation 3 software, targeting original games and the authentic VSH/XMB.**

[![CI](https://img.shields.io/github/actions/workflow/status/fabegalo/ps3-native/ci.yml?branch=main&label=CI)](https://github.com/fabegalo/ps3-native/actions/workflows/ci.yml)
[![Milestone](https://img.shields.io/badge/milestone-M0%20%7C%20bootstrap-555)](#current-status)
[![Experimental](https://img.shields.io/badge/status-experimental-orange)](#current-status)
[![License](https://img.shields.io/badge/license-BSD--3--Clause-blue)](LICENSE)

[English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Build](#build-and-check) · [Commands](#command-contracts)

</div>

> **Experimental research with a commercial level completed locally.** The banner is concept art. Angry Birds Trilogy Classic 1-1 reached its original **LEVEL CLEARED** screen with **29,850 points**, virtual controller input, physics, saves and native trophy progress. General compatibility and original VSH/XMB boot remain unverified.

Built on [ps3recomp](https://github.com/sp00nznet/ps3recomp) by **Ned Heller / sp00nznet**, following the shared architecture of [x360-native](https://github.com/fabegalo/x360-native), [ps2-native](https://github.com/fabegalo/ps2-native) and [xone-native](https://github.com/fabegalo/xone-native). The goal is an authentic **system → game → system** lifecycle; the management launcher does not imitate the XMB.

<a id="current-status"></a>

## Current status

| Area | Demonstrated | Not yet demonstrated |
| --- | --- | --- |
| PPU / SPU AOT | Project-owned synthetic programs compiled and executed; SPU DMA verified | Generic commercial game execution |
| RSX graphics | Upstream D3D12 pixel/depth regression validated on a local GPU | Playable titles or broad RSX coverage |
| Import / preparation | Read-only inventory, PPU AOT, hash-bound diagnostic native startup | Complete generic module loading and playable title launch |
| Original firmware | Original VSH 4.93 entry executed by AOT in a bounded local diagnostic | Complete VSH/XMB boot, system navigation, or game return |
| Platforms | Windows x64 locally validated; Windows, Linux and macOS CI configured | Runtime certification across all planned targets |

## Build and check

Requirements: Git, CMake 3.25+, Ninja, Python 3.11+ and Clang with a C/C++20
toolchain. On Windows use **clang-cl**, MSVC headers/libraries and Windows SDK;
`cl.exe` alone cannot compile the upstream builtins. Reuse an installed toolchain.
On Linux install SDL2 development files; on macOS install SDL2 (e.g. Homebrew).
The checked-in CI builds Windows, Linux and macOS; ARM targets remain planned.

```sh
git clone --recurse-submodules https://github.com/fabegalo/ps3-native.git
cd ps3-native
# Existing checkouts: git submodule update --init
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
cmake --build build --parallel 3
ctest --test-dir build --output-on-failure
```

Windows, from an x64 developer prompt with clang-cl, CMake and Ninja on PATH:

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang-cl -DCMAKE_CXX_COMPILER=clang-cl
cmake --build build --parallel 3
ctest --test-dir build --output-on-failure
.\build\ps3-native.exe --help
```

`scripts/devshell.cmd` can initialize an existing Visual Studio x64 environment;
it does not install tools or change the machine environment. This source-tree
launcher delegates to the configured Python interpreter and CLI. It is not yet
a relocatable end-user distribution. No ZIP or Release is produced in M0.

## Command contracts

On POSIX the launcher is `build/ps3-native`; Python can also invoke the same CLI:

```sh
python src/ps3native/cli.py inspect "/path/to/game/PS3_GAME"
python src/ps3native/cli.py --catalog .local/catalog import "/path/to/PS3UPDAT.PUP"
python src/ps3native/cli.py prepare "/path/to/readable/EBOOT.elf"
python src/ps3native/cli.py prepare --fixture ppu
python src/ps3native/cli.py run --fixture ppu
python src/ps3native/cli.py prepare --fixture spu
python src/ps3native/cli.py run --fixture spu
python src/ps3native/cli.py system
```

Suggested local layout: `content/games/<title>/PS3_GAME/` and
`firmware/PS3UPDAT.PUP`, both ignored by Git. Originals may also stay on another
drive; pass their existing paths to `import` without moving or duplicating them.

| Command | Actual M0 behavior |
| --- | --- |
| `inspect PATH` | Read-only recursive inventory, file sizes/SHA-256, PARAM.SFO metadata, PUP table/version text and ELF/SELF/PKG identification. JSON output. |
| `import PATH` | Same inventory, atomically saves a manifest outside originals; references original paths, never copies game trees. Identical imports reuse the content ID. |
| `prepare PATH [--cache PATH]` | Single readable big-endian PPU ELF64 ET_EXEC: upstream parsing, OPD/TOC/import analysis and actual PPU AOT C generation. Receipts hash input, adapter, upstream and outputs. Returns **3** because general native build/dependency certification remains blocked. |
| `prepare --fixture ppu\|spu [--build-dir PATH]` | CMake generates, compiles and links the explicitly synthetic fixture with the existing upstream runtime. Incremental compiler/header/tool dependencies are tracked by CMake/Ninja. |
| `run --fixture ppu\|spu` | Checks locked upstream and fixture hashes, executes the compiled synthetic fixture and returns its real result. |
| `run PATH` | Starts a hash-bound native diagnostic module for that exact input revision, or returns **3** when none is prepared. Missing runtime support stops with **86**. |
| `system` | Returns **3**: original VSH/XMB boot and system/game lifecycle are not implemented. |

### Native startup diagnostics

Supply a readable ELF derived locally from your own original. RPCS3's official
portable `--decrypt` tool can provide it; RPCS3 is not the execution backend.
Never put the ELF, keys or generated code in Git. Generate AOT first with
`prepare EBOOT.elf`; its JSON returns the cache directory even when returning
3 to indicate the native build is still pending. Then:

```sh
python src/ps3native/cli.py prepare /original/PS3_GAME --build-native --elf /local/EBOOT.elf --aot-dir /local/aot-cache
python src/ps3native/cli.py run /original/PS3_GAME
```

The offline startup slice includes the entry, small OPD pointer tables and
reachable direct targets. After a stopped run reports a missing PPU target,
repeat preparation to extend the slice and incrementally rebuild. There is no
compilation during guest execution, interpreter or JIT fallback. HLE calls need
an audited implementation; unsupported instructions/calls stop with 86.
Sessions verify original, ELF, generated-code, binary, runtime and configuration
hashes, separate writable HDD state, and stop after 20 seconds or when logs
cross 1 MiB. A diagnostic start is not gameplay.

Exit codes: **0** completed operation; **2** invalid/missing input, I/O or tool
failure; **3** unavailable execution/preparation stage. Fixture preparation/run
preserves compiler/process error codes. Content IDs include relative names,
sizes, kinds and file hashes; no signed firmware authenticity is claimed.
Links/junctions and malformed SFO/PUP bounds are rejected. A codegen cache hit
rechecks all recorded output hashes; changed input or adapter uses another cache.
Interrupted stages never replace valid published caches. M0 temporarily stages
one executable (maximum 256 MiB); it does not stage entire games. Treat originals
as stable during inspection; this is not a filesystem snapshot or security sandbox.

## Architecture and dependency

The seven shared boundaries follow
[x360-native](https://github.com/fabegalo/x360-native), with
[ps2-native](https://github.com/fabegalo/ps2-native) and
[xone-native](https://github.com/fabegalo/xone-native) as companion references:
management launcher; content/catalog; preparation/native execution; compatibility
runtime/HLE; Original GPU/Native GPU; original system/games; session supervisor/
host adapters. Their current ownership and approval rules are in [AGENTS.md](AGENTS.md).

The submodule base and `deps.lock.json` fix ps3recomp to
**`e85647a33ce5f9391788f0e3f52ab395a7fe6a89`** (upstream HEAD inspected on
2026-11-29, after v0.20.0). Nine hash-locked patches separate AOT codegen,
PPU, SPU, memory/processes, LV2 services, RSX/D3D12, host devices, firmware clients
and session/host integration. Their source files do not overlap; the lock records
each patch and every file's before/after hashes. These adaptations add strict stops for missing direct/
indirect PPU targets, unhandled LV2 and SPU interpretation, gates HLE dispatch
to audited services, retains registered process-spawn callbacks, uses live
memory accounting and correct UTC wall time on Windows. No runtime
is copied. PPU register,
VMX, endian, OPD/TOC and memory behavior, and SPU local store, DMA and channels
come from upstream. These tiny fixtures do not certify complete ISA, exceptions,
SPURS, synchronization or floating-point fidelity. Upstream has interpreter and
title-specific paths: they are not approved production fallbacks in ps3-native.

| Backend | Upstream availability / current evidence |
| --- | --- |
| D3D12 | Windows; real pixel regression locally validated on NVIDIA RTX 4070. |
| Vulkan | Linux-only opt-in `-DPS3RECOMP_RSX_VULKAN=ON`; requires Vulkan headers, guest shaders need glslang. Not locally validated. |
| Metal | Apple-only; guest shader translation needs glslang + spirv-cross. Not locally validated. |

Original fidelity and Native enhancements must share RSX contracts and coherent
PPU/SPU/RSX state. M0 adds no renderer or enhanced GPU mode. Hosted CI excludes
the GPU runtime test because its runners have no certified D3D12 adapter; the
test remains mandatory on an appropriate local GPU host.

## Validation and the next real blocker

Local Windows x64 Release, Clang 22.1.8, CMake 3.31.6, Python 3.13.17:

- PPU: own PPC64 ELF → upstream OPD analysis/lifter → native compilation →
  upstream ELF loader/dispatch → big-endian result **42**. Wrong-result control fails.
- SPU: own instructions → upstream lifter → native execution → real MFC GET,
  four-word increment and PUT; all **16 bytes** checked in LS and main memory.
  Corrupt-input control fails. No interpreter is invoked by this straight-line test.
- RSX: upstream NV4097/guest vertex and fragment program draw, D3D12 hardware
  render/readback; four Z16/Z24S8 depth-clear cases, **256 pixels per case**.
  Three draws must be white; the occluded draw must remain black.
- Catalog/preparation: SFO/PUP bounds, Unicode paths, idempotency, originals,
  revisions, actual generated-code changes, cache reuse/tampering and unavailable
  commands. A symlink case is explicitly skipped if the host lacks link permission.
- Runtime: missing/unaudited HLE, LV2, PPU and SPU interpretation stop; real
  mutex contention, callback retention, allocation/free accounting and clock
  results are checked with synthetic contexts.

Own fixtures remain the public regression inputs. A user-provided retail game
was also tested locally through original CRT startup; its code and derived
outputs stay ignored. No Sony SDK was used. Windows x64 is the local
validated build; Linux/macOS evidence belongs to the CI run for the actual commit.
Windows/Linux ARM64, macOS Intel/Apple Silicon coverage and Steam Deck runtime
must be reported separately from the CI runner's particular architecture.

The local **EL CHAVO KART (BLUS31198, 01.00)** session reaches the original
PPU CRT/static constructors, original SFO metadata and a local NP pool without
sign-in. It initializes GCM, opens the real D3D12 1280×720 output, maps 10 MiB
of main memory into RSX IO, registers three display buffers and executes an RSX
FIFO label fence and a screen-clear command. Original startup creates the
`FlipPump` and `_SPU_printf_server` threads, an event queue and a connected port.
The authorized original firmware 4.93 `libsre.prx` now supplies `cellSpurs`:
440 PPU functions and 149 exports are compiled and bound separately from HLE.
Its original initializers create an exclusive group of five SPUs and a normal
one-worker group. All six native host workers enter original firmware SPU code;
the kernel reaches `0x13F4`. Group join waits for actual completion, and synthetic
mailbox/restart regressions check exit statuses 42 and 17. Terminal SPU stops
unwind the owned execution engine instead of resuming translated callers.
Streamed code is prepared offline, matched against the complete loaded payload,
and checked byte-for-byte on function entry/return. DMA writes retire stale code;
active code changes and unknown targets stop explicitly.

Real D3D12 ZPASS reports and GPU timestamps now preserve command order without
presenting early. The hardware fixture checks 4096 visible samples, zero occluded
samples, and 256 samples after a partial depth clear. Prepared flips return their
original queue indices and wait for GPU submission; the current backend explicitly
blocks more than one prepared frame in flight until display surfaces are retained
independently. An open backend window still does not verify a game frame or menu.
El Chavo prints `FIOS 1.3.5 initialized` and reads Brazilian Portuguese from
the host UI language. It creates installation data through bounded HLE staging,
copies and synchronizes the original 96,738-byte icon, and atomically publishes
the directory with a real SFO. The copied icon matches the original SHA-256.
The next boot preserves and recognizes this installation. Offline study of the
original `basic_plugins` game interface confirmed `sysSizeKB=3` for GAMEDATA;
unknown content size remains NOTCALC. That HLE boot stopped at
`sceNpTrophyCreateContext`; its placeholder context/signature path remains blocked.
The authorized original trophy client (123 functions, 28 exports), trophy service
(2,076 functions, 61 exports) and `libsysutil` (390 functions, 225 exports) are now
compiled and resident locally. The latest original-library startup waits for the
named IPC area initialized by VSH; the bounded 30-second run did not reach a menu.
LV2 named mapper operations now honor create/open modes, geometry, quotas and
missing-object errors, without substituting a fabricated system page. VSH and the
game both load at `0x10000`. Process-owned VM/AOT tables and real shared-memory
aliases pass synthetic isolation tests in the same runtime. PPU workers retain
their owning address spaces and stacks; actual LV2 thread create/start/join/exit
calls and process IDs now preserve isolation. Prepared PRX initialization and
exports retain separate state at equal addresses. A negative control exposed
scalar and vector accesses to the root process. Strict AOT restricts the existing
inline memory span to the root process; private mappings use runtime accessors
with validation and coherence. Regenerated vector operations and cache-line
clearing use the same memory/coherence path. Registered stacks and heaps are
checked before scanning general allocations; a covered range stops the scan.
Other HLE/LV2,
SPU/RSX and original process-CRT integration still stop explicitly. Simultaneous
original VSH/game execution remains pending.
Original game frames remain unverified.

A separate bounded diagnostic compiled all 12,116 functions of the original
VSH 4.93 ELF and entered its original startup with its ELF priority, stack and
TLS, and `/dev_flash/vsh/module/vsh.self` as argv[0]. Raw lightweight-mutex
sleep/wake channels, opaque process parameters and named IPC event ports now
pass shared regressions; the real VSH proceeds through those operations and
passes resident PRX registration (484/486), original export/import binding and
its original unresolved-import handler. Hash-bound original SELF control attributes
now preserve the original permission decision for debug cleanup (988); the
unsupported upstream TTY alias is disabled in strict execution. Attribute parsing
checks SELF/ELF header correspondence and records both hashes; it is not SELF
signature verification. Exclusive named mutex creation now uses the existing real
mutex, checks key uniqueness and removes the key on final destruction. Open-only
imports have distinct handles retaining the same object, including condition
wait/reacquire after closing the creator handle. Adaptive mutexes remain blocked.
The real VSH now reaches `sys_sm_get_params` (380, LR `0x000CA040`). One LV2 System
Manager state is initialized by the host session, accepts service-11 VUART messages
and invalidates their availability on session reset. Firmware 4.93 maps payload
bytes 1/2, word +4 and doubleword +8 to four big-endian **u64** outputs, written in
argument order a,b,d,c. Synthetic regressions cover permissions, pending/reset
state, stale ingress, bounds, partial writes and canaries. No verified startup
payload source is available locally, so default execution stops explicitly there;
no default boot reason or fixed RPCS3 values are substituted.
Offline inspection located the producer in `sysmgr_ss.fself`, embedded in the
verified 4.93 LV1 ELF (inner ELF file offset `0x211D40`). Its `0x80019DB4`
constructor supplies payload version 2 and a zero reserved byte; host ingress now
rejects other layouts without replacing available state. The service-11 sender
at `0x8001C188` obtains the two reason bytes from System Manager state, the u32
from a SYSCON `0x1310` response (via `0x80022A50`), and the u64 from the active
LPAR record at +`0x60`. These are proven data paths, not verified startup values:
the SYSCON response and session-specific state are still unavailable locally.
The VSH generation was replaced for pin `e85647a33ce5f9391788f0e3f52ab395a7fe6a89`,
rebuilt in Release and executed again: original startup still reaches syscall 380
and stops explicitly for the missing message (exit 86 after 1.171 seconds).
A read-only hardware reproducer is `tests/sm_params_ps3_probe.c`, optionally built
with `make -f tests/sm_params_probe.mk` using an existing PSL1GHT installation.
It requires an appropriately permitted process, records all four u64s and canaries,
and does not grant privileges. Record hardware, firmware and startup conditions
with its output. Only C/PowerPC syntax was checked here: the installed LLVM lacks
PowerPC code generation, and neither a linked hardware probe nor hardware results
are available. No XMB menu or original VSH frame has been shown.
With the existing local VSH-bound build, reproduce the same stop using
`python src/ps3native/cli.py run .local/work/boot/firmware/system-game/vsh.elf --build-dir build`.
An explicitly authorized diagnostic adds `--experimental-sm-boot`: only for the
bound VSH path, it supplies the unverified reference values a=0, b=0, c=0x200, d=7
used by [RPCS3](https://github.com/RPCS3/rpcs3/blob/master/rpcs3/Emu/Cell/lv2/sys_sm.cpp),
with the original four-u64 ABI. It uses `.local/state-sm-diagnostic` and marks its
result `experimental_sm_boot: true`; inherited overrides and fixture/game use
are rejected. No other service gains experimental results. This real path passed
380 and exposed an AOT jump-table defect, now corrected generically for constant
`lis/addi` and `lis/ori` bases. That run exposed the legacy global 213 MiB pool:
prior VSH allocations prevented its subsequent 213 MiB container reservation.
LV2 now accounts for parent/child reservations and process-bound quotas in one
ledger, with private allocation ownership, inherited quotas and busy teardown.
Synthetic regressions verify exhaustion, release, isolation and exact capacity
return; they do not certify simultaneous VSH/game execution. Empty mapper address
reservations no longer commit RAM. Named memory opens have process-owned references
to one shared backing; live mapped-reservation teardown and unverified container
privilege policy still stop explicitly.
The original initial VSH quota is still unverified and has not been increased.
The repeated experimental boot now stops at that explicit boundary (exit 86 after
0.570 seconds), without publishing the legacy game quota or fabricating ENOMEM.
All 59 local Release tests passed, including real D3D12 GPU checks. This remains
experimental startup evidence, not an XMB frame or gameplay.
Further static study of the local 4.93 CoreOS decrypted `default.spp`
(`fd0de19b7c259c7550bd83303a71b9827d57c9005ad4076b24aedba7ae88e116`),
using parameters from its original SPU verifier; both sections passed their HMAC
checks. The `PS3_LPAR` profile specifies a 16 MiB real-mode area and a dynamic
total, while `SCE_CELLOS_PME` specifies a `0x660000`-byte reservation. System
Manager computes the PS3 partition total from hardware repository `muN/size`
entries before subtracting that reservation; LV2 then accounts for its own memory.
These profile fields do not establish the initial free VSH quota. The hardware
repository inputs and complete kernel boot accounting remain unverified; no quota
override is applied in normal execution. Decryption/integrity checks are separate from signature trust
and original code execution.
An additional, explicitly authorized diagnostic uses `--experimental-sm-boot
--experimental-memory-boot` for at most 20 seconds, with separate
`.local/state-memory-diagnostic` storage. It applies RPCS3's unverified 240 MiB
reference quota to the same LV2 ledger and labels the result
`experimental_memory_boot: true`. Inherited overrides, game/fixture use and use
without the explicit SM profile are rejected. The real VSH now passes staged PPU
thread creation/start (52/53), kernel condition waits, PRX loading on a memory
container, namespace/version-aware original imports, and the original
`libfs_utility2` start/stop/unload cycle. Unload revokes guest backing, releases its
LV2 charge and rejects live or stale AOT calls. Directory streams preserve UTF-8
names and shared file handles; configured flash2/flash3 volumes return verified
EBUSY on repeated mount. The audited `C0000006` FAT and UDF branches retain their
distinct embedded EINVAL and ENOTSUP results. System Manager 382 records event
readiness with its original permission predicate, without generating events.
The next original module, `sys_audio.sprx` (1,180 prepared PPU functions and 116
exports), loads and executes its initializer. Sessions currently configure no
forwarded USB peripherals (`usb_devices: "none"`). USB clients have distinct IDs,
real blocking receive/close lifetimes, coherent ordered output and untouched empty
device arrays; unverified permission profiles and device forwarding stay blocked.
The real VSH now passes thread 12's live priority change from 500 to 1. The same
runtime owns PPU admission at offline AOT checkpoints, blocking/wakeups and mutex
priority inheritance; privileged priorities use the original SELF predicate.
No timer quantum is guessed. Synthetic workers in separate address spaces now
share the same two PPE admission slots and priority order; full original child
startup remains pending.
The boot also passes shared-memory search/mapping, original memory ACL creation,
the resident system SPU group and its original thread descriptor, named event-flag
creation, and the priority -200 audio worker. System SPU switch parameters are
retained; executing that configured switch protocol still stops explicitly.
Four of seven discovered VSH/audio SPU images are prepared, with unsupported images
unregistered. A separate synthetic descriptor executes and joins through exact
AOT code matching; changed or ambiguous code is rejected.
The real VSH now initializes/imports its single LV2 RSX Audio context (128 KiB),
connects three original event queues and prepares interrupt delivery. IDs, endian
outputs, DMA buffer addresses, queue generations and mapping revocation are tested;
the HLE mixer cannot run while the original context owns the output. A real Windows
audio test also verifies output reuse after original-device finalization.
The original kernel explicitly sends initial prefill requests when arming DMA;
these are now delivered separately from playback completions. The real VSH passes
the original audio module start, registers its USB drivers and publishes/consumes
the original audio service through LV2 config events. Regressions cover real queue
delivery, cloned payloads, endian headers, registration/removal, late listeners and
event consumption on size/copy failures. Matching one-shot listeners and queue
backpressure still stop explicitly. Bluetooth routing is explicitly empty; absent
audio endpoints return the audited original error without changing outputs.
The real VSH passes `sys_storage_configure_medium_event` (612) and named mutex
import. One LV2 catalog supplies all three existing filesystem translators and
publishes actual directory-backed HDD/flash/disc attachment changes through
the config bus. Queue generations, removal/insertion order, failed copyout,
Unicode paths and real reads are tested; raw sectors and geometry remain blocked.
Without a product-mode exception, the real stop remains `sys_ss_get_cache_of_product_mode` (873, LR
`0x0052BDE8`). The 4.93 kernel queries LV1 repository `ss/param/product/mode`,
copies one byte and uses `0xFF` on repository-read failure. Neither the actual
node value nor that failure has been established for this session.
[RPCS3's fixed `0xFF`](https://github.com/RPCS3/rpcs3/blob/master/rpcs3/Emu/Cell/lv2/sys_ss.cpp)
is not hardware evidence. Permission/whitelist ordering and null-argument EINVAL
are implemented; an unbound successful query remains blocked without writing.
The separately authorized `--experimental-product-mode` requires
`--experimental-sm-boot`, runs for at most 20 seconds, uses
`.local/state-product-mode-diagnostic`, and marks `experimental_product_mode: true`.
Only syscall 873 receives the explicitly unverified byte `0xFF`; inherited flags,
fixture/game boot paths and invalid profiles are rejected. This does not extend
the exception to other firmware, GPU or audio fields.
The actual VSH run with all three authorized diagnostics passes 873, starts more
original threads and stops at `sys_storage_get_device_info` (609, thread 25,
LR `0x0050F124`) for flash device `0x0100000000000001`. Its 64-byte result includes
sector count at `+0x28`, sector size at `+0x30` and flags at `+0x38`; this VSH caller
reads flag `+0x3A`. Directory-backed volumes do not provide verified raw-device
geometry or flags. The root check and absent-controller EINVAL mapping are tested;
known devices without metadata still stop with their output untouched.
The separately authorized `--experimental-pause-threads` diagnostic requires
`--experimental-sm-boot`, a bound original VSH and a duration of at most 20 seconds.
It uses `.local/state-thread-pause-diagnostic`. Unimplemented service-entry gates
and the storage-info metadata boundary suspend the calling thread without executing
the operation, writing output or returning a result. Other threads retain both PPE
execution permits; ordinary wakeups cannot resume suspended threads. GPU reports,
invalid-argument/ownership guards and missing AOT code remain strict stops. The
supervisor terminates the diagnostic and records `paused_threads`; `reported_cia`
can be stale because AOT does not update CIA at each instruction. This suspension
changes timing and does not establish PS3 behavior.
The explicitly authorized `--virtual-storage` profile adds two persistent FAT16
images for writable flash in separate `.local/state-virtual-storage` state
(`.local/state-virtual-storage-diagnostic` with System Manager diagnostics).
Each image has 32,768 actual 512-byte sectors, 2,048-byte clusters, two FATs and a
fixed root directory. These are virtual-device design parameters, not measured
PS3 geometry. Existing directory-backed state, firmware resources and saves are
not migrated or overwritten. The single mount catalog and existing LV2 descriptor
table serve image-backed directories/files; other image operations stop instead
of falling back to host directories. Creation, truncation, read/write, seek,
stat/fstat, directory enumeration and sync use actual FAT entries/chains. Audited
root creation modes `0700`/`0600` map to FAT attributes; stat maps them back by the
4.93 kernel rules (directory `0711`, file `0600`). Sector size comes from the BPB,
directory size from allocated clusters, and dates from on-disk FAT timestamps.
Long Unicode names, mirrored allocation tables, volume leases, atomic image
replacement, growth, exhaustion and malformed images have focused regressions.
This bounded FAT16 profile does not certify general FAT or physical PS3 storage.

The real original VSH completed registry initialization and persisted its own
registry data in the image, then read its original 480p/720p/1080p/272p layout
resources from read-only `/dev_flash`. The latest bounded diagnostic initialized
D3D12 on the RTX 4070 and reached the supervisor's duration limit (20.149 seconds
including shutdown), with storage-info/configuration threads still suspended
(609/610) and the main thread now at syscall 867 package `0x19004`, LR `0x0047FA90`.
The original kernel path `0x2294DC -> 0x22A6A8 -> 0x22B49C` copies eight bytes
from the secure-service response only after success. The original LV1 labels
the eight-byte operation `aim_get_ps_code` (`0x80001610` in its nested service).
Its producer and session inputs are not implemented; no console/model data or successful response has
been substituted. The original AIM and isoldr were prepared offline with isolated-domain AOT and
compiled with the existing Windows x64 Release toolchain; neither has been linked
into the VSH boot or executed. The same SPU registry now separates isolated images
from GameOS dispatch, and compiled STOP continuations validate NPC and resume
targets. Unknown isolated channels and DMA still stop explicitly; isoldr uses
privileged channels 64/73 whose session producer remains unverified. Before starting
AIM, the original LV1 also requests encrypted EID data through service `0x17000`
(packages `0x17001/0x17002` at `0x800036B4/0x800035CC` in the nested service).
The corresponding device data and secure session inputs are not established by
the prepared firmware images. No missing-data error is forced to select the VSH fallback. The full
81-test suite passed, followed by focused isolation regressions after channel
guards were added. Preparation and compilation do not establish secure-service execution. No XMB frame or game
menu is verified.
`make -f tests/product_mode_probe.mk` and `make -f tests/storage_info_probe.mk`
build read-only hardware probes with an existing PSL1GHT toolchain. The storage
probe accepts an optional hexadecimal device ID and captures all 64 raw bytes;
`storage_info_probe.elf --stat /dev_flash2/etc/backup` captures all 52 stat bytes
with canaries, including `st_blksize` at `+0x2C`, without modifying the volume.
`storage_info_probe.elf --appliance-info` captures the eight raw bytes and status
of syscall 867 package `0x19004`, with surrounding canaries.
Record firmware/hash, model, caller authority and boot conditions with each JSON;
permission denial does not establish a value. Neither probe has been built with
PSL1GHT or run on a PS3; local PowerPC frontend syntax checks pass.
Host audio consumption, original system-SPU synchronization and playback completion
interrupts are not connected yet. No samples, timestamps or completions are fabricated.
The initial AV clock/PCM mode still needs a verified boot-state source; the
[Sony Linux register reference](https://github.com/torvalds/linux/blob/master/sound/ppc/snd_ps3_reg.h)
documents fields/reset values, not the settings inherited at this VSH call.
`ps3-native-contracts rsxaudio active` verifies active-ring reset and initial requests
without original files. Hardware/reference comparison needs the serial ring and
AV registers `0x6000`, `0x6004`, `0x6200`..`0x6800` at that same call boundary.
The VSH has not produced an XMB frame or original audio.
Windows Release regressions include real D3D12 GPU tests; this is
experimental original boot evidence, not gameplay certification.
The public `system` command remains blocked.
TTY output preserves binary bytes and real write counts. Read-only game-data
checks validate paths, SFO category and output ranges; empty directories are not
installed content. Directory-backed writes remain confined to the audited mkdir
and active installation paths; explicit virtual flash writes use the FAT image. Links,
metadata replacement and diagnostic budget overruns stop explicitly. LV2 and
HLE file calls share descriptors, counts and coherent guest-memory writes.
System-language queries use supported configured/host values; other
system preferences and unmapped languages stop explicitly.

All 47 discovered game SPU ELFs, two embedded firmware ELFs and two verified raw
firmware payloads are compiled locally: 51 registrations with input/tool/output
hashes. Explicit boundaries separate original code from constant data in four
payloads; all loaded data remains intact. This is preparation coverage, not complete
control-flow, ISA, frame or gameplay certification.

A local startup test of **Angry Birds Trilogy (BLUS31054, 01.00)** compiled
15,735 PPU functions; the current cache registers all eleven discovered SPU programs
(including firmware). Preparation coverage does not certify every runtime path.
The real EBOOT printed `Engine started`, initialized the SPU service,
and passed HTTP module `0x0001` using original `libhttp` (HTTP and HTTP Util share
one image) and `libssl` AOT bindings. The original ATRAC3plus client, common ADEC,
ATRAC3 and ATRAC3plus providers then completed their module-start paths. Shared
PRX data linkage now resolves optional ADDR32 data references and opaque exports;
code fixups, nonzero addends and TLS remain unsupported. The original CEX
`sys_lv2dbg` also completed initialization, selected using opaque process flags
and the real HDD boot flag. Its syscall 956 returns the retail 4.93 kernel's
verified `ENOSYS`, without accessing arguments. Audited original clients for
music, RESC, user/NP, AV chat, PAMF/SAIL, fibers, GEM, camera and input now pass
the requested boot module sequence. The real EBOOT prints `Modules loaded` and
`SPURS initialized`, opens the D3D12 backend and executes initial RSX commands
with a completed semaphore fence. Shared LV2 contracts preserve opaque process
parameters, authenticated privilege checks, config subscriptions and unclaimed
input state. RSX mode `0x800` selects the original masked notification path.
The mode-9 depth tile (local offset `0x740000`, size `0x3A0000`, pitch `0x1400`)
now retains its real D3D12 depth/stencil surface. CPU/SPU accesses that require
unverified physical compression conversion stop explicitly, as do dirty ownership
changes and overlapping ZCULL use without verified invalidation. Unused ZCULL
aliases may be configured and one may be used while the others have no draw history;
pending or completed use of both aliases still requires verified invalidation.
Real GPU depth queries verify 4096 visible samples, then zero after clearing only
the report counter. Pending FIFO commands are drained before context changes.
RSX packet `0x108` now controls primary scanout VBlank enable/disable without
resetting counters. LV2 semaphore waits/posts reserve tokens for FIFO or guest-priority
waiters, with timed cancellation and overflow checks. With the earlier host bootstrap,
the real boot starts task, stream-loader and unpack workers and opens `stream.dat`. The original NetCtl client
(131 AOT functions, 31 exports) initializes using Sysutil's audited local 32-entry
client callback registry; network state and VSH transport are not fabricated.
That path stopped in NP at `_sys_heap_create_heap` (`0xB2FCF2C8`). The authorized
original `liblv2` CRT (330 AOT functions, 157 exports) now executes through the
existing loader, initializes TLS/heap memory and registers `cellProcessElf` and
`sysPrxForUser`. Combined ELF registration preserves ignored fields and null-range
semantics; syscall 462 returns the original retail 4.93 `ENOSYS` without touching
arguments. LV2 now owns prepared PRX load IDs, batch loading and the two-phase
original start protocol; exports link before original initialization, and the
shared AOT import bridge preserves the caller's TOC save slot. Original SELF
authority metadata supplies the audited process-identity query. The offline Sysutil
producer now creates the original two-bank shared-memory transport and named LV2
mutexes/conditions. Original clients retain their AOT initialization and IPC;
unknown requests stop with a bounded packet capture, without a fabricated response.
Named condition imports retain their parent mutex and share real waits/signals.
The loader registers `_sysProcessElf` from validated `PT_PRX_PARAM` metadata;
multiple resident ELFs retain separate imports/error handlers in the same process.
The real Angry Birds boot now completes original Sysutil and all seven core PRX
initializers, links 23 EBOOT import libraries and hands off from the original CRT
to game code. Five original SPURS kernels now execute. Original RTC, HTTP/SSL,
ATRAC, music, game and AV configuration clients start. LV2 name lookup returns
the actual loaded module ID or the original missing-module error, per process.
The game consumes original PARA replies for video device count, state and device
information. The approved native virtual output exposes the existing 720p RGB
mode, no PS3 AV connector and no protected KSV session. Unavailable colorimetry
uses the representation audited in original VSH; latency is its software default,
not a host-monitor measurement. Pending backend initialization retains the request.
Ring-wrap, malformed-payload and missing-device controls pass. Configuration
`SET 0x4B07` confirms only the already active native mode after backend readiness;
mode changes and unaudited options stop. The game consumed this reply and
continued RSX initialization. Function-address imports (flag `0x2000`) now use
prepared local OPDs through the same namespace/version and lifecycle dispatcher;
they remain separate from original exports. The real game passed the callback
and consumed original `GAME/bootCheck` and `GAME/close` replies through one HLE
content transaction. Disc boot reports measured free space and the size fields
left zero by original basic_plugins/VSH; the client preserves disc dirName output.
The game opened stream.dat and started more workers. It also consumed original
NP manager subscription/status and NP Basic context/presence replies. The server
keeps real offline context registrations, rejects duplicate nine-byte IDs and
delivers the empty presence completion once through the original LV2 event queue;
queue failure cannot publish success. NP status remains offline without an
authenticated session. Original current-name and `USRI/getList` requests now read persisted local
profiles and the selected user. Selection is an eight-digit ID in
`.local/state/current-user`; names come from `dev_hdd0/home/<id>/localusername`
(up to 63 UTF-8 bytes). This creates no NP account. A missing NP cache returns
the original filesystem error; existing caches needing decoding remain blocked.
The game consumed `GAME/open` for game data through the same HLE transaction,
including measured free space and the original RET_NONE size fields. Original
GEM normal initialization, promotion and ownership/Move enumeration queries now
use the kernel-audited contract; disabled USB/Bluetooth routes expose no Move
devices. Input preferences use persisted `on`/`off` values in
`.local/state/pad-rumble` and `.local/state/magnetometer`; missing or invalid
values stop explicitly. Both original IPC and direct HLE calls share these
values and the corrected common Sysutil error range. SPU group-wide event-port
disconnection removes bindings without discarding queued events. The original
loader restart at `0x808`, two game SPU images and the original GEM job kernel
and initialization overlay now have verified offline preparation: eleven images
with no unsupported instructions. The verified loader restart now uses the existing
SPU stack-reset dispatcher, including strict indirect calls. Host Sysutil service
access shares the guest mutex ownership and waiter queue, preventing a lost reply
wakeup. Language queries preserve the original SDK compatibility encodings.
The offline Sysutil server now authenticates trophy communication signatures with
HMAC-SHA1 and RSA/PKCS#1 on Windows, using parameters from an exact hash-verified
local `np_trophy_util.prx` (`PS3_NATIVE_TROPHY_SERVICE_PRX` at configuration).
Those firmware-derived parameters remain local build inputs; never distribute them.
The original AOT client consumed real context and handle allocations and the
required-space query (`NPTR/o`). Preparation authenticates the signed TRP catalog
(`PS3_NATIVE_TROPHY_PACKAGE`); execution checks its digest and measures the actual
backing filesystem allocation unit. The offline service commits the hash-bound TRP
and a per-user HLE database under `/dev_hdd0/.native-trophies`, validates both on
reopen, and delivers actual installation progress through the original LV2 event
protocol. Catalog counts, grades, hidden flags and platinum parents come from the
authenticated catalog. Protected VSH trophy databases remain unsupported and are
preserved; the native HLE format does not claim compatibility with them.
Angry Birds consumed the offline SAVE lease,
backend initialization, absent-save metadata and original callback cancellation.
It now consumes trophy installation (`NPTR/i`) with the original nested
`platinumId/flag_id` response. Its original callback consumer now opens the verified
Sysutil mutex/condition roots and connects both IPC banks. Strict SPU GETLLAR reads
hold the same line lock as writers; a concurrent negative control reproduced torn
128-byte snapshots before this fix. The real boot passes the former SPU assertion,
delivers trophy callbacks, starts loading threads and consumes the native audio
state query. It presents its loading indicator at 1280×720 in real D3D12 readbacks.
Before audio-service integration, a traced boot reached this in 13.7 seconds after
correcting excessive memory-validation scans, then stopped because the MIOS2 queue
was absent. The supervised audio path now runs the original CRT, `sys_io` and
`sys_audio` startup in an isolated guest process. Original code creates MIOS2;
its workers, USB initialization and buffer reservation execute through the same
LV2. Original startup now completes: it creates and configures system SPU group
`0x20A`, initializes the process-owned RSX Audio mapping and receives the original
prefill notification. The game opens the named MIOS2 event flag and the service's
actual shared backing through process-owned references. Aliases preserve bytes,
permissions, one allocation charge and PPU/SPU reservation invalidation. The main
runner uses the same managed VM; ELF segments, TLS and stacks are committed
explicitly. The real boot reads `audio.pck` through the original positional-read
control `0x8000000A`, preserving its cursor and publishing actual byte counts.
Owned event-flag clearing and the original MUSC background-policy request now
pass; active background playback remains unsupported. Offline discovery now retains
anchored single-entry constructor/destructor tables, including SPU target `0x066E0`.
After an original Bink store reclaims inactive `.reload` bytes, dispatch preserves
other verified segments and compares the complete target segment; changed code and
unrelated DMA replacements remain rejected. The real RTX 4070/D3D12 boot reaches
the original animated title screen, **PRESS START BUTTON**, confirmed by GPU readback
and the user. The shared RSX event queue now retains pending notifications under
backpressure and waits for prior callbacks before changing their shared argument.
Physical Start and release reach the game through the original `sys_io` AOT client
and its LV2 device bridge. The game consumes the original absent-NP-subject error,
SAVE type 0/1 ownership, absent-save metadata and normal read-operation completion.
Explicit Windows diagnostic input can also register an original LDD software
controller; the native input manager assigns its logical port while XMB is inactive.
Bounded button commands pass through original AOT registration, insertion and reads,
without requiring a physical controller. Real Start completed three SAVE transfers
and atomic publication, including original completion option `0x112`. The original
game, episode and level menus respond to Cross; the phase 1-1 opening cinematic runs.
The original client loaded 53,749 authenticated save bytes, then recreated the save
with `reCreateMode=2` and completed replacement before loading phase 1-1.
Native SAVE fixtures cover
durable staging, opaque binary transfers with ring backpressure, exact byte counts,
normal and authenticated secure records, atomic publication and metadata reload.
This HLE format lives under the configured HDD’s `.native-savedata` directory;
it does not impersonate PS3 SFO/PFD or device identity. Protected PS3 saves remain
preserved. Native secure/normal reads authenticate before publication, and recreation
retains the previous revision until commit. Other update modes, early read-error
envelopes and interrupted-transfer recovery remain gated. Identity gamma `1.0` uses
the existing video state; other gamma values remain gated on D3D12.
Fresh creation, secure loading and recreation are validated in the original title.
The shared SPU dispatcher retains verified relocatable DMA code at multiple local-store
placements; 37 original SPU images run through the title and level-loading path.
Original nonzero stereo PCM reaches the existing WASAPI output, whose endpoint
dequeues submitted frames. Audibility and decoded-audio fidelity remain unverified.
Classic 1-1 reached the original **LEVEL CLEARED** screen with **29,850 points**:
LDD input drove aiming and launches, the tower collapsed and the pig was defeated.
The original client published its three save files and unlocked trophies 1 and 47.
Continue then loaded Classic 1-2 with its original world and HUD.
The bounded LDD adapter supports four analog axes and queued button releases that
preserve the held stick. This validates this local level, not general title compatibility.
Offline NPTR operation `7` now commits native progress before returning the original
nested platinum response. Native `PS3NTRP2` stores actual ordinary RTC ticks with
integrity checks and atomic replacement; locked V1 states remain readable.
Parent-specific automatic platinum and its audited one-second timestamp increment
have synthetic regressions. No secure clock or original VSH trophy popup is claimed.
The previous black world came from confusing NV308A COLOR_FORMAT with NV309E FORMAT:
POINT was lost and parameter data overwrote fragment instructions. Strict routing
now follows the audited original objects and preserves offsets. A FIFO regression
checks rebinding, instruction canaries and lifecycle; unknown objects/formats stop.
The independent [PSL1GHT producer](https://github.com/ps3dev/PSL1GHT/blob/master/ppu/librsx/commands_impl.h)
confirms the aligned destination plus pixel-offset protocol; no RPCS3 code is used.
Regressions cover private PPU entries/TLS, PRX nonresident start and revocation,
process-owned event/mutex/condition/semaphore handles, named flag references,
immutable SPU descriptors, RSX Audio mappings, USB, memory and real IPC
notifications. Original AOT images with equal guest PCs have distinct host symbols.
God of War I now opens `gow1.psarc`, loads the original
NP/video modules and authenticates its trophy context. Pending SPU-group joins
release their PPE permits; original lwcond waits now share the existing mutex
queues, including priority, transfer, timeout and retained destruction. Live SPU
local-store reads and four-word mailbox writes now use the executing AOT context;
the original renderer SPUs print `Renderer_SPU: Startup`. God of War I consumes the
native installation of its 36-trophy set and releases the context and handle.
It then reaches graphics setup and stops on a mode-7 `C32_2X1` tile: the physical
compression and sample-layout contract is not verified. No menu or gameplay is verified.
The original VSH secure
startup remains a separate unresolved path. Unsupported repeated loads, data teardown, rollback and start options
still stop explicitly. Windows x64 Release validation covers 139 CTests, including
real D3D12 GPU regressions, IPC lifecycle and process-metadata negative controls,
at ps3recomp `e85647a33ce5f9391788f0e3f52ab395a7fe6a89`.
Network/TLS exchanges, decoded-audio fidelity and general gameplay compatibility
remain unverified.

A bounded child-start diagnostic also compiled all 12,884 functions of the
original `GOW1.self`. Its boot path, priority 1001 and 32 KiB stack match the
original selector's exit-spawn call; this does not implement the parent lifecycle.
The real child initializes SPURS/FIOS, opens `GOW1/exec/gow1.psarc`, and starts the
original `libvdec`/`libsmvd2` modules by AOT at its module-load request. Decoder
output is not verified. The original `sys_fs` client now uses the existing HLE
storage backend through direct LV2 dispatch, avoiding recursive import binding.
Memory containers and the read-only filesystem controls have shared regressions.
After rebuilding the child and original clients for the current dependency pin,
the original CRT now enters `libsysmodule` with the child's verified SELF control
attributes. The offline Sysutil server now answers its initialization queries;
the real boot reaches trophy installation. No game menu or gameplay has been shown.

The added **God of War Collection (BCUS98229, 02.00)** has a read-only catalog and
four locally decrypted, structurally validated PPU ELFs. Its initial EBOOT has
9,951 PPU functions compiled locally and 13 SPU programs plus two verified AOT
code variants prepared, including
the original SPURS firmware. The authorized original `libnet.prx` is also bound
by AOT: 358 PPU functions, 100 exports and its genuine module-start entry.
Native startup passes its initialization path and reads `defaultSettings.cxml`.
Recognizing actual callback-stack allocations fixes an earlier EFAULT that
prevented SPURS and sound-library initialization. The original six SPURS workers
now start; the host stereo mixer starts and an eight-channel guest port opens.
The original WWS kernel now handles DMA interrupts using its register save/restore
routines at LS 0x3FEC0. Offline-compiled variants check all 320 actual bytes and
resident ownership on every call, including cache hits; unknown bytes stop.
The shared preparation also compiles call-return entries for resumed SPU tasks.
The eight-channel audio port starts with verified stereo mixing and real host
consumption. SCREAM initializes and startup reads/decompresses data. Controller
queries report measured host connections/capabilities, without an implicit pad
or fabricated pressure/sensor support. Port settings preserve requested modes
independently of measured device capabilities, including disconnected ports.
The original `libgcm_sys` is now compiled, bound and started through AOT
(262 PPU functions, 102 exports). Its LV2 bridge supplies backed RSX allocations,
an actual interrupt queue, IO mappings, shared labels/reports, FIFO control,
uncompressed tiles and display buffers. The VSYNC startup opens the D3D12 window.
Frontend semaphore acquires wait; backend releases require real GPU completion.
Basic pad packets now deliver measured buttons/sticks and connection errors;
actuator requests validate the 8-byte ABI and the host result. Extended pressure
and sensor packets remain blocked. FIFO DMA contexts distinguish device and
report semaphores; the original initialization now passes its device-ready wait.
ZPASS uses completed D3D12 occlusion queries and actual GPU timestamps in nanoseconds.
The GPU clock's epoch has not been compared to NV47 hardware. Types 2–5 are always
unsupported, including reset/disabled/empty intervals: the previous zero shortcut
was removed because their packed payloads are not verified. Enable/disable and reset
commands remain ordered and preserve the independent ZPASS accumulator.
RSX owns the 60000/1001 Hz guest video clock. Original display-queue commands wait
for GPU completion and the next eligible VBlank; D3D12 presents the selected buffer
and LV2 delivers the original interrupt events. FIFO references require GPU completion.
Real GPU regressions verify retained rendered buffers and fresh CPU-written VRAM.
God of War produced two black scanouts through this path. Original setjmp/longjmp
now remains entirely AOT: offline return points bind to live frames, guest stacks,
threads and contexts; nonlocal returns unwind abandoned host calls and retain the
restored guest state. Foreign, stale and unprepared targets stop. The real boot
passes JPEG error recovery and relative filesystem probes (ENOENT, without host
path resolution) and RSX context packet `0x301`. ZCULL regions now use one RSX
table; D3D12 completes preceding work before publishing a binding and retains
separate depth/stencil surfaces across region changes. Real RTX 4070 regressions
verify samples, stencil contents, rebindings and rejection of uninitialized or
incompatible surfaces. Unsupported aliases, formats and counters stop explicitly.
A two-thread GPU regression reproduces and fixes a FIFO/window-title deadlock:
only the window owner updates its title. The earlier active-geometry diagnostic
reached `ZCULL_STATS` (`0x1800`, argument `0x02000640`). The current real boot stops
at the first such request, before publishing an unverified reset value. No new
game scanout or menu was verified. Conditional rendering resolves the report's DMA
address, waits for preceding GPU work and latches its predicate until the next
render-enable command; real GPU/FIFO tests check visible/hidden draws, accumulated
samples, main/local guest reports, endian order, completion fences and bounds.
A focused RTX 4070 regression also verifies D24S8-to-RGBA texture bytes for eight
depth/stencil patterns across all 4096 pixels, completed fences and no present;
a deliberately wrong stencil oracle must fail. It does not validate physical
compressed-memory layout or CPU/SPU coherence of compressed regions.
Only one active LV2 RSX context is supported; context switching, bound Z16/MSAA,
region aliases and importing uninitialized depth contents remain explicit gaps.
Pass
`run ... --enter-button cross` or `circle` explicitly; no preference is inferred
from language/region. No interpreter is used.
The ZCULL reference audit uses [RPCS3 RSXZCULL.cpp at 8d6b42e](https://github.com/RPCS3/rpcs3/blob/8d6b42e78adae5cc4685b45ecf2f370273e91810/rpcs3/Emu/RSX/RSXZCULL.cpp),
its RSX/LV2/Vulkan callers, [PSL1GHT definitions](https://github.com/ps3dev/PSL1GHT/blob/master/ppu/include/rsx/gcm_sys.h),
and PRs [10823](https://github.com/RPCS3/rpcs3/pull/10823) and [12645](https://github.com/RPCS3/rpcs3/pull/12645).
No GPL implementation is incorporated.

| Report | Reference behavior | ps3-native evidence |
| --- | --- | --- |
| 1: ZPASS | Precise GPU samples or optional boolean approximation | Real single-sample GPU counts; no boolean substitution |
| 2/3/4: ZCULL_STATS/1/2 | Explicitly unimplemented; active/inactive sentinel values | Packed NV47 counters unknown; no guest result published |
| 5: ZCULL_STATS3 | Inverse-visibility approximation | Hardware semantics unknown; no guest result published |

`ps3-native-rsx-reports probe` emits JSONL for the same 64×64 scene used by
`tests/zcull_ps3_probe.c`, including all eight regions, visibility, reset and surface
changes. With an existing open PSL1GHT toolchain, `make -f tests/zcull_probe.mk`
builds the optional PS3 ELF; capture its stdout with an existing homebrew loader.
No PSL1GHT toolchain or real PS3 was available here, so that ELF is **not built or
hardware-validated**. `python tests/compare_zcull_probe.py native.log ps3.log`
compares case values without comparing clock epochs; exit 2 denotes missing hardware
or counter gaps. Matching this finite probe alone does not certify NV47 fidelity.

The same optional ELF accepts `--tile9` to observe depth/stencil clear and draw
with compression 0/9. It records a fixed input pattern, a 64 KiB hash and the
first 4096 CPU-visible bytes after completed GPU labels; these observations have
no invented golden output and are not consumed by the ZCULL counter comparator.
The [envytools NV40 decoder](https://github.com/envytools/envytools/blob/master/nvhw/comp.c)
is an MIT technical reference for separate stencil, not evidence that its byte
layout matches RSX/NV47. This additional hardware probe is also unbuilt/unrun.
The optional `--tile7` run compares compression 0/7 with surface AA modes 0/3,
recording seeded color memory, completed clear/draw operations, and the same raw
byte evidence. RPCS3 currently uses a linear copy for `C32_2X1` with an alternative
interpretation commented out; this does not establish physical NV47 semantics.
The mode-7 probe has no golden output and has not run on hardware here.

No selector transition or gameplay is verified. Original and derived
proprietary files remain outside Git.
Kernel mutex creation/destruction, FIFO/guest-priority waiters, timeout cancellation,
recursion and try-lock errors have synthetic regressions. Contended priority
inheritance has live donor-update and withdrawal regressions with the PPU scheduler
active; it remains blocked without that scheduler. Condition mutex reacquisition uses the same waiter queue.
Module availability and per-API execution approval are separate. Attribute and
video layouts, live mapper quota/backing, real waits/callbacks and disc boot
metadata have focused synthetic regressions; unsupported compressed-memory conversions remain blocked.
PPU worker creation/exit/join, priority lookup and SPU resource limits also have
regressions. Windows waits enforce their monotonic deadline after the host timer
wakes. Resource initialization does not enable unprepared SPU execution.
Once-initializer publication, event creation/connection, SPURS attribute flags
and printf callback registration have focused regressions. Prepared flips stay
in the FIFO until consumed; request-time callbacks and frame-skipping catch-up
are disabled in strict execution. Fatal diagnostics exit without guest teardown.

**Next task:** finish original CRT/static initialization through strict stops,
expand prepared indirect targets and audit reached services with real regressions.
Continue original game initialization and validate a real game frame before
claiming menu or gameplay support.
The HLE allowlist and runtime guards stop where coverage ends; production
completeness and broad ABI coverage remain unproven. Existing title-specific
upstream hooks are not generic compatibility.

Dynamic SPU images/overlays need content fingerprints, LS load address/span,
runtime/lifter revision and relocation identity, AOT preparation outside active
execution, and invalidation on DMA/code writes. Unknown images must block with
an actionable diagnostic. No JIT/interpreter fallback is authorized by M0.

## Original firmware / XMB preparation

PUP import records identity, bounded entry tables and a readable version entry
(0x100). It does **not** verify Sony signatures/HMAC, decrypt, extract dev_flash,
load a PRX, or execute VSH. Encrypted SELF, readable ELF, AOT-generated output,
compiled module and executable session are distinct states.

The upstream [FIRMWARE_LLE.md](external/ps3recomp/docs/FIRMWARE_LLE.md) documents
`tools/lift_prx.py`: user-supplied **already decrypted** PRX → relocated image,
functions, imports and exports → `ppu_lifter.py --raw --base` → compiled module.
Its SPURS example is not proof of XMB boot. Keep such outputs in ignored local
storage, separate from HLE, preserving original module hashes, firmware revision,
base/relocations and explicit NID ownership. Never distribute derived output.

`src/ps3native/firmware.py` validates an already decrypted PRX, uses the pinned
upstream relocation/lifter tools and emits a hash-bound AOT receipt. Pass that
receipt directory as `PS3_NATIVE_FIRMWARE_DIR` in the existing CMake configuration.
Only explicitly selected libraries own their exports; `--additional-library`
shares one image and lifecycle. Missing original exports cannot silently fall back
to HLE. A module-start entry requires explicit `--module-start` preparation.
Preparation and runtime reject image overlaps and reserved scratch/TLS
areas. Own synthetic PRX tests verify stack/TOC/TLS preservation, cached-artifact
tampering, export mutation and missing-export rejection. Local original extraction
and decryption use RPCS3 only as an offline tool; guest execution uses ps3recomp.
Bulk memory/string writes invalidate existing PPU/SPU reservations. Direct SPU
imports validate the ELF and publish real COPY/FILL/INFO records; protected imports
remain gated. Event receives wait for real events and return registers r4–r7.

VSH/XMB additionally needs authenticated firmware extraction, its complete module
graph and loader contracts, dev_flash resources/fonts/icons, LV2 services,
users/storage/saves, controls, library discovery, and supervised game launch/return.
These dependencies and the generic execution gate block original XMB today.
ISO/disc and PKG extraction, DLC/install management and GUI packaging are future
work; identifying a container is not supporting its execution.

## Licensing

Own code: [BSD-3-Clause](LICENSE). ps3recomp: MIT with additional bundled licenses,
including its default LGPL-2.1 ATRAC decoder. See [third-party notices](THIRD_PARTY_NOTICES.md).
[RPCS3](https://github.com/RPCS3/rpcs3) is a behavioral/technical reference;
its implementation is not copied. Supply your own lawful originals; no games,
firmware, keys, proprietary SDK or proprietary generated code are distributed.
