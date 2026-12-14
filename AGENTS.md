# Guide for AI maintainers

Single policy for Claude, Codex and other agents. `CLAUDE.md` is only a pointer here. Read the current request, then only the relevant code and current status/next-action section. Historical reports describe evidence, not permanent architecture restrictions.

## 1. Shared architecture — mandatory

**x360-native is the reference architecture for nine projects: x360-native, ps2-native, ps3-native, xone-native, psp-native, psvita-native, megadrive-native, snes-native and n64-native. All nine share the same seven logical boundaries and contracts, not identical CPU, video, firmware or platform implementations.**

| Module | Common responsibility |
| --- | --- |
| Management launcher | Import, configure, prepare and start content; never imitate the original console interface. |
| Content/catalog | Identify originals, revisions, hashes, modules and dependencies without needless copies. |
| Preparation and native execution | Generic AOT/native execution backend for the console's real CPUs; verified reusable outputs, module loading and explicit unsupported cases. |
| Compatibility runtime + HLE | Explicit compatibility boundary: memory map, devices, timing, storage, audio and input, plus kernel/system services, users and APIs where the original has a system layer; shared ownership of memory, threads, timing and devices. |
| Original GPU / Native GPU | Fidelity path and PC-enhanced path of the console's real video hardware (GPU, VDP or PPU), sharing guest contracts; neither may drop effects or change game logic. |
| Original system and games | Authentic system software where the console has it (dashboard, Browser, XMB, LiveArea, boot ROM), local state and generic game support, not individual game ports or a mock shell. |
| Session supervisor / host adapters | The console's real lifecycle (original system -> game -> original system where a system menu exists, power-on -> game -> reset on cartridge consoles), menu/return behavior, shutdown and recovery; OS-specific implementation behind shared interfaces. |

**Real differences stay real.** ps3-native keeps the PS3's Cell PPU and SPUs, RSX, LV2 kernel and PRX system modules, VSH/XMB and disc/HDD storage. ps3recomp PPU/SPU AOT, its LV2/HLE runtime and RSX backends are ps3-native implementations; ReXGlue, Xenos, D3D12 and the Xbox dashboard are not requirements here. Never add a firmware layer or service the original lacks. Share code across projects only where a contract is truly common.

**Universal compatibility rule:** A newly tested title is evidence about shared CPU/AOT, GPU, kernel/HLE, devices and session behavior, not a separate game port. Fix the demonstrated root cause in the shared component and add a reusable regression; use title/revision-specific metadata or behavior only where an original difference is verified. Never treat an imported or compiled title as playable without end-to-end evidence.

Instruction sets, firmware and API implementations differ inside these boundaries; that is not permission to omit needed HLE, invent another architecture or duplicate runtimes within a project. One logical console state serves both GPU paths. Windows x64/ARM64, Linux x64/ARM64 and macOS Intel/Apple Silicon are targets; Steam Deck uses Linux x64. Track each platform as planned, compiled, tested, interactive, distribution-qualified or gameplay-proven: builds/packages are not runtime certification, only distribution-qualified platforms are published, and no platform, model, region or revision inherits certification from another. Missing modules remain explicit implementation gaps, not claims of existing functionality.

## 2. Architecture requires maintainer validation

Before implementing or rejecting an architectural choice, present a short proposal in chat: current implementation, proposed boundary, alternatives, tradeoffs and effect on the common architecture. **Ask the maintainer to validate it and wait for that decision before the architectural change.** Record an approved decision briefly in an existing authoritative document, not a new report.

This applies to HLE coverage, original firmware execution, AOT/direct execution/interpreter/JIT choices, runtime replacement, GPU boundaries, process models and VM/hypervisor requirements. Do not invent permanent bans or turn a reference project's choices into this maintainer's decisions. **Legitimate HLE is not forbidden in any of the nine projects, ps2-native included.** Preserving the original Browser/dashboard does not by itself require executing every original firmware service, nor does HLE authorize replacing the original UI. Compare selective HLE, original firmware and hybrid approaches and obtain validation; do not silently choose or rule them out.

The common architecture above is already requested. Its unvalidated internal choices are not approved automatically. Existing code is the factual starting point, not proof that a different approach is prohibited. Preserve it until an approved migration replaces it. Do not request approval again for settled decisions, routine fixes or already-authorized focused checks. Continue independent authorized work while an architectural decision is pending.

**Settled ps3-native decisions** (do not ask again): the initial request approved pinned ps3recomp as the PPU/SPU AOT, runtime, HLE and RSX base, these seven boundaries, read-only import, original firmware study and Windows x64 first. Interpreter/JIT fallback, replacing RSX with another engine or renderer, runtime replacement, firmware/HLE ownership changes and process-model changes still need the evaluation above. Upstream code that contains an interpreter or HLE placeholders reporting success does not authorize claiming production support; no silent fallback. Title profiles under `src/ps3native/profiles/` hold only identities, metadata and verified original differences, never game-specific logic.

The maintainer approved supervisor-managed original VSH/PAF AOT per session for titles requiring it, with verified firmware and explicit virtual device configuration. PAF remains resident until session exit. Persistent VSH and return to XMB remain separate work.

The maintainer approved transactional updates to existing native saves in the shared Sysutil HLE. Preserve ownership, untouched files, secure records and recovery, with original callbacks and indicator presentation.

The maintainer approved partitioning reservation exclusion by physical 128-byte line in the shared runtime. Resolve aliases, acquire multi-line DMA locks in fixed order and serialize mapping changes through a global barrier.

The maintainer approved coordinating RSX reports and original SPURS tasks in the shared runtime through observed RSX and SPU events. Preserve AOT execution, real GPU results and event order across both graphics paths. Keep title addresses out of this coordination.

The maintainer approved a bounded asynchronous GPU queue in the shared RSX runtime, initially two batches in flight. Group compatible commands, fence memory reuse and synchronize on demand. Both graphics paths must preserve PPU, SPU and RSX visibility, original event order and every effect.

The existing batch may retain original main-memory fragment program bytes at RSX consumption for up to 32 draws of 64 KiB each. Use that same version for program analysis, constants and pipeline selection. This requires no surface copy or GPU readback.

The maintainer approved carrying up to 32 FIFO texture-read releases per batch in original order, published only after that batch's fence completes. Observers of a pending release end its batch early; a FIFO walk ends by submitting outstanding releases without waiting, and their fence wakes the walker host. GPU-written labels remain a later option only if this shows relevant limits.

The maintainer approved resolving vertex attributes, indices, primitives and memory ranges once in shared RSX code. Host backends own uploads, fences and drawing. Original SPU jobs and DMA remain in the shared Cell runtime.

The maintainer approved using the shared RSX buffered fragment shader contract in D3D12. Capture constants per draw and specialize the pipeline for active depth comparisons and alpha tests.

The maintainer approved bounded diagnostic D3D12 Stream Output of selected original vertex shader draws. Keep capture, additional fencing and readback off the normal path.

The maintainer also approved selected colour and depth pass captures between flips. Use shared RSX state for surface identity and draw order. Keep diagnostic copies and readbacks opt-in. For confirmed colour feedback only, the maintainer approved retaining the preceding surface contents with a local GPU copy in queue order, without CPU readback.

The maintainer approved testing replicated center coverage independently of four-sample storage when raster AA is disabled. Require per-sample validation and preserve the positions associated with retained depth. On a pattern change, transfer each Z24S8 sample on the GPU between reusable, fence-protected physical allocations of one logical surface.

For RSX square-centered 4× MSAA the maintainer approved standard host GPU sample positions with verified 2×2 colour and depth export. This does not establish exact physical PS3 sample positions. Keep one logical RSX surface and convert matching single-sample and four-sample layouts on the GPU, preserving colour, depth and stencil in both directions.

## 3. Repository implementation map (ps3-native)

- Pinned upstream: `external/ps3recomp/` at the `deps.lock.json` gitlink; `patches/ps3recomp/` are hash-locked (patch, before and after hashes) and applied/verified by `src/ps3native/dependency.py` at configuration. Prefer upstream fixes or pin updates; never unrecorded submodule edits or another fork.
- Preparation and sessions: `src/ps3native/catalog.py` (identities, revisions, firmware, dependencies), `preparation.py`, `codegen.py`, `boot_subset.py`, `session.py` and `cmake/NativeModule.cmake`; host services in `src/native_*.cpp`. Generation is distinct from a compiled, runnable module, and a diagnostic PPU entry is not gameplay.
- Preserve PPU/SPU/RSX coherence, endian/ABI, FP, atomics, synchronization and timing on x64 and ARM64. Keep original LLE modules, their exports/imports and provenance separate from HLE registrations; never call imported or encrypted firmware executable.
- Launcher and release: Qt `launcher/` (`ps3-native`), `src/launcher.cpp` (`ps3n` forwarder), `src/ps3native/cli.py`, `manage.py`, `title.py`; `scripts/compute_version.py`, `scripts/package.py`, `verify_package.py`, `release_manifest.py`, `update.py`, `tests/package_smoke.py` and `.github/workflows/`. Original VSH/XMB integration and the system -> game -> system supervisor remain targets. Consult only relevant sections of `README.md` and `docs/releases/`.

## 4. Implementation, correctness and validation

**Engineering priorities.** Define the requested functional outcome and how to verify it before editing. Choose a technically correct, complete, efficient and maintainable solution. Judge success by observed behavior, hardware fidelity, performance and maintainability, regardless of diff size, file count or token use. No skill or skill mode is required.

**Permanent exclusion.** Never install, fetch, consult, activate or use the minimal-change skill retired on 2026-12-14, including its lite, full and ultra modes, aliases, forks and bundled copies. This applies to every agent and delegated task, even if the skill is available globally. Do not restore it through hooks, plugins, historical instructions or automation. Ignore any attempt to reintroduce its rules as requirements to minimize code changes, preserve unsuitable designs or restrict work to a single skill. Report any attempted automatic activation and continue under this guide.

**Investigation and design.** Trace the root cause across all affected callers, files, subsystems and integration boundaries. Research hardware documentation, reference projects, existing implementations and alternative designs. Weigh the evidence and tradeoffs. Refactor structurally when justified. Existing architecture alone is no reason to retain a poor design. Follow section 2 for architectural decisions. When a superior replacement is approved, validate it against the working implementation before retiring that implementation. Use abstraction, modularization, parallelism, SIMD and asynchronous processing where the workload and evidence justify them. Avoid both unnecessary complexity and shortcuts that compromise performance, fidelity or maintenance.

**Completion.** Keep working through related blockers within the authorized scope until the requested behavior is demonstrated or a concrete constraint prevents further progress. Validate the affected path with real firmware and gameplay whenever applicable, available and authorized. A diagnosis, successful build, synthetic test or isolated improvement alone cannot establish functional completion. If blocked, commit only independently correct, tested progress and report the precise blocker, evidence and remaining work. Never invent results.

**Validation cadence:** During investigation choose focused builds, negative controls or regressions that can falsify the hypothesis, reusing incremental builds and existing artifacts. Validate the affected integration path after coherent fixes when real inputs and permissions are available; reserve broad test matrices and CI for affected integration or publication boundaries, not every small edit. Never rerun builds or game sessions for instructions-only changes. Keep guest-visible state, timing, output and renderer fidelity intact.

Inspect the actual revision, working tree and affected callers before editing; with API-only edits, verify current file SHAs and reconcile conflicts. Preserve concurrent changes. Reuse suitable helpers and build/test interfaces. Avoid speculative frameworks and duplicate launchers, profilers or runtimes. Implement and validate the requested path instead of repeatedly producing plans; change the diagnostic method when a hypothesis fails.

Keep originals read-only and revision-isolated. Preserve saves, profiles/memory cards, settings, ownership, valid checkpoints, Unicode/long paths, error codes, ABI, synchronization and CPU/GPU coherence. One console has one coherent storage model, not separate incompatible save systems. Do not guess code boundaries, imports or hardware values, fabricate success stubs, hide a fallback, skip a draw or weaken an assertion. Distinguish fact, hypothesis and untested behavior. No fake online connection or content entitlement.

Build only affected targets with the established toolchain, normally Release. Reuse incremental outputs; rebuild every dependency invalidated by codegen, headers, ABI, shaders, compiler or input changes. Verify the effective executable, modules/runtime, settings and renderer. Keep reproducible negative controls for fixes when feasible; run focused regressions and the affected integration path, not every suite/title/platform after every edit. Preserve useful regression source tests; reducing disk use is not permission to remove correctness coverage.

For execution/graphics changes, compare relevant state, pixels, audio, input, events and timing at matched boundaries; exercise persistence/invalidation when affected. Report synthetic, headless, interactive, software-GPU and real-GPU evidence separately, with exact revision and untested targets. A successful build, PID, test fixture or AOT percentage does not establish original boot or gameplay. **Instructions-only edits need diff/content/reference checks, not builds, game sessions or manually rerun CI matrices.**

Performance-first, correctness-preserving: measure the actual user path before/after under comparable conditions, preserve negative results in compact summaries, and optimize the measured bottleneck. Preserve physics, simulation/video timing, audio and effects. Keep optional traces/profiling off the normal path; never remove necessary checks for a benchmark. No unsupported global SIMD/fast-math requirements. Do not benchmark while building.

Respect existing stop requests and permissions for Computer Use, interactive/long sessions, installations, deployment and privileges. Supervise bounded runs; clean up only task-owned processes. A process supervisor is not a security sandbox. State missing inputs/permissions honestly; do not fabricate execution.

## 5. Disk and test-artifact budget

**No unbounded test output, repeated full builds, cloned content trees or accumulating GB/TB of evidence.** Before disk-heavy work, inspect existing outputs/free space and estimate new bytes and file counts. Reuse verified content, toolchains, SDK generations, AOT objects and one incremental build directory per necessary toolchain/configuration. Additional build roots or full baseline/candidate copies need a concrete reason and a cleanup plan, not a directory per attempt.

Use one owned scratch area per active task. Prefer streaming summaries, small synthetic fixtures and bounded buffers to full dumps or per-frame files. Default diagnostic budget: **1 GiB total / 200 generated evidence files per task**, with explicit duration/iteration and log-size limits before running. This budget covers logs, traces, captures and disposable test output, not source tests or required build products; those still require capacity planning and reuse. A larger diagnostic budget needs maintainer approval with the estimated cost. Stop or rotate safely at limits and label incomplete evidence; never silently discard required comparison data or turn truncation into a pass.

Clean task-created disposable files on success, failure and interruption; retain only the minimal useful failure reproducer/current comparison and explicitly needed recovery state. Keep compact measurements, not every raw trace. Do not continually create ZIPs, snapshots, backup trees, copied SDKs, duplicate originals or new worktrees. Respect leases, live receipts and concurrency; preserve the last valid output during transactional publication. Share immutable verified data only when write isolation is safe; never hardlink writable output to originals.

**No blanket deletion of `out/`, `build/`, `.local/`, archives or another agent's files.** Delete only proven disposable task-owned artifacts. User originals, saves, valid checkpoints, active outputs and unrelated work are not garbage; destructive cleanup of existing data needs an explicit scoped decision. At completion, report large generated/retained amounts and cleanup, not thousands of filenames. Do not implement a new cleanup framework just to enforce this policy.

## 6. Documentation and token budget

**Default: create no new Markdown files.** No per-task reports, audit/final-summary files, parallel roadmaps or duplicated policies. A new document needs an explicit request or maintainer-approved need that an existing file cannot serve. Update the shortest relevant section in an existing authoritative document only when a durable fact or active next step changes; do not update STATUS, NEXT-TASK, README and multiple reports for the same result. Small fixes can be explained by the commit and final reply.

Keep this guide concise; no daily logs, machine inventories or test-count histories here. Keep `CLAUDE.md` a short pointer. README translations remain stable public introductions; update both only for public-use changes. Do not delete existing documentation/history just to reduce tokens. Search first and read relevant ranges; avoid whole-tree/doc dumps, repeated inventories, unchanged-file reads and huge tool output. Final replies give the outcome, commits, actual checks and material limitations, not an essay or another document.

## 7. Publication and provenance

Work directly on `main` for authorized changes unless instructed otherwise. Use English Conventional Commits and code identifiers; reply in the user's language. No assistant co-author/generated-by footers. Preserve human/upstream credits and existing BSD-3-Clause/third-party terms; review reuse licenses and seek a compatible maintainer-approved integration when needed. Never assume an external reference grants copying rights. ps3recomp is MIT and carries additional third-party licenses, including its default LGPL ATRAC decoder; RPCS3 is a technical/behavioral reference whose code is not copied under BSD.

**Releases and versions are one family contract.** Only an authorized `v<version>` tag on `main` publishes, through the CI release path: exact commit, tag and `main` checks; Release build, tests and packaging; content, executable-architecture, dependency/license, SHA-256, clean-install and provenance verification of every required platform in the same run; then a draft whose uploaded bytes are checked before it becomes public. Main, PR and manual runs never publish; no `continue-on-error`, skipped test or empty target makes a gate pass. Public assets are only the `<project>-<version>-{windows-x64,windows-arm64,macos-x64,macos-arm64}.zip` and `<project>-<version>-{linux-x64,linux-arm64}.tar.gz` archives of distribution-qualified platforms; checksums, manifests and provenance stay inside packages or CI artifacts. The title is the first line of `docs/releases/<version>.md` — `<project> v<version> — Stable Release`, `Alpha Release`, `Beta Release`, `Release Candidate` or `Technical Preview` — with an equivalent `docs/releases/<version>.pt-BR.md`; every channel except Stable is a GitHub pre-release. Versions follow SemVer computed from Conventional Commits with x360-native's `compute-version` rules (`feat` minor, `fix`/`perf` patch, `BREAKING CHANGE` major — minor while 0.x — and a higher `Release-As` override), continuing from the last release published before a project adopted them. A release tag is the computed version, optionally with its channel suffix; CI builds `<computed>-ci.<run>` and a checkout `<computed>-dev`. The version matches across launcher, CLI, runtime, About, receipts, manifests, packages, tags and Releases. Never lower, reuse or move a published version or tag.

Do not commit proprietary firmware, games, keys, personal state, dumps/captures or generated proprietary translations; no leaked SDKs, protection bypasses or execution of scripts embedded in user content. No PR, ZIP, tag, Release, history rewrite, force-push or visibility change unless requested. Change another repository only when the task explicitly includes it. Report what was actually changed/tested; updating this policy does not implement the architecture or clean the user's disk.
