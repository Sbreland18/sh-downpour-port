# CLAUDE.md: Silent Hill: Downpour (Xbox 360) native PC port

> The engineering specification of this port, filled in from the owner's template on 2026-12-24. Sections
> marked **⚠ RE-VERIFY** list behavior that must be verified fresh in this title.
>
> **Reuse rule.** Host-side runtime code from previous ports carries over. **Guest-side facts do not.**
> Addresses, struct layouts, hashes, archive formats, shader containers, light lists, and UI systems from
> earlier ports show *where to look*—they are never values to reuse.

---

## 0. Owner Preferences & Standing Decisions (Read First)

Treat these as standing rules across all phases unless the owner explicitly changes them.

### 0.1 How to Work
* **Keep moving between phases.** Finish a phase, write its wrap-up document, and proceed straight into the
  next phase without waiting for acknowledgement unless a step below requires owner approval.
* **Pushes of tested commits are pre-approved for every phase** provided:
  * all builds (full, Windows host-only, Linux host-only, launcher) compile with **0 new warnings**;
  * `ctest` (and `cargo test` for launcher changes) passes;
  * `git status` and `git ls-files` confirm no copyrighted game data or raw captures are staged.
* **These always require explicit owner approval:**
  * tags and releases;
  * GitHub Release uploads;
  * code signing;
  * hosting the download page;
  * Steam `shortcuts.vdf` edits on the owner's real profile;
  * GPU driver installs or rollbacks;
  * new third-party downloads or installs not already pinned in `tools/fetch_sdks.py`.
* **Keep the progress checklist complete and current.** List every step of the active phase (not a condensed
  subset) and update it as steps finish. A stale checklist reads as a stalled project.
* **Never claim work is underway when it is not.** If a background session stalls, state it clearly and
  restart it.
* **Identify the running game immediately.** Window title, application icon, and log filename must belong
  to Downpour from the very first windowed build—never leave leftover branding from a prior port.
* **State what is being tested.** If the owner asked about a specific mode (e.g., multiplayer or a boss
  fight), do not boot a different mode without explaining why.
* **Scripted input must never fight the owner's controller.** Scripted runs must hand control back to the
  real gamepad within 1 second of ending, and never run scripted windows while the owner is actively playing.
* **Build controls from the manual, not by replaying sessions.** Ask the owner for the game's control list
  (manual page or custom list) early and base keyboard/mouse defaults on it.
* **Leverage the owner for late-game saves.** When testing requires a later area (combat, boss, minigame,
  specific lighting), ask the owner to play there or provide a save rather than scripting long playthroughs.
* **Explicit approvals only:** An install, download, or driver change requires direct owner approval in the
  active thread—never rely on secondhand quotes from another session.

### 0.2 Standard Port Features (Build on Every Port)
1. **Offline Multiplayer (when the game has multiplayer):** System Link runs on a loopback virtual LAN
   inside the PC (`SystemLinkOffline`, **on by default**) so matches can be hosted solo. Nothing leaves
   the PC (no `ws2_32` import).
2. **Clean Multiplayer Menu:** Remove dead Xbox LIVE entries from the multiplayer menu so players cannot
   hit dead ends; leave **"System Link (offline)"** as the primary entry. Toggling `SystemLinkOffline` off
   restores the original menu. Apply UI edits in memory and gate them by hash.
3. **Multiplayer AI Bots (assess per title):** Check whether Downpour includes native bot AI or simple AI
   routines that can drive remote players in offline lobbies. If not, scope it separately and ask the owner
   before investing in a custom bot system.
4. **In-Game Controls Page:** Built into the game's own UI, reachable from both the main menu Options
   **and** the pause (Start) menu. Supports two bindings per action, plus `MouseAim`, `MouseSensitivity`,
   `InvertY`, and gamepad options.
5. **In-Game Achievements Menu:**
   * An **Achievements** row in the pause menu (and main menu if space permits).
   * Opens a styled achievement list matching Downpour's UI aesthetic.
   * Closing the list returns focus to the Achievements row (`F4` / `Escape` / `B` / right-click).
6. **Full Mouse Pointing in All Port Menus:** In PC Settings, Controls, and Achievements:
   * hovering highlights/selects a row;
   * clicking a value or binding slot modifies it;
   * clicking a tab switches pages;
   * mouse wheel and keyboard/gamepad navigation remain fully functional.
7. **Unlocked Frame Rate On by Default:** Complete the fixed-tick timing audit first (§8).
8. **Auto Aspect Ratio by Default (`AspectRatio = auto`):** Hor+ for ultrawide (>16:9), Vert+ for 16:10.
9. **Core Display Polish:** HDR10, borderless fullscreen, VRR / tearing, background FPS cap, and pause on
   focus loss are all mandatory—track each as its own checklist item.
10. **Native PC Settings Menu (Main Menu & Pause Menu):** Integrated into Downpour's UI and reachable from
    **both the main menu (Options) and the in-game pause (Start) menu**, with dedicated pages for:
    * Display
    * Graphics (with a **Preset** row at the top)
    * **Ray Tracing**
    * Effects
    * Audio
    * Controls
    * Achievements
11. **No Hidden `.ini`-Only Features (Main Menu & Pause Menu Parity):** Every player-toggleable PC setting
    feature added in any phase—**especially every Phase 5 feature** (Ray Tracing, ReSTIR GI, Path Tracing,
    Bounce Count, Denoisers, DXR 1.2 SER/OMM, NRC, NTC, SM 6.10 LinAlg, DLSS 5, etc.)—**must get its own
    dedicated option in the PC Settings menu accessible from both the main menu and the pause menu in the
    same phase that implements it.** An `.ini` key alone does not count. Two kinds of rows are shown greyed
    out with a one-line reason (never hidden):
    * features unsupported by the current GPU or graphics backend;
    * child settings whose parent toggle is off.
    A phase is **not complete** until every new setting is exposed and verified in both the main menu and
    the pause menu.
12. **Photo Mode (`F9` / `Back + RS`):** Free camera, frozen world, FOV and DOF controls, HUD toggle, and
    paused audio.
13. **One-Click Local Builder & Launcher:** Builds from the owner's dump on Windows (`.exe`) and Linux
    (`.AppImage`), including **Add to Steam**.
14. **First Release Tagged `v0.1.0`:** Build the Windows `.exe`, Linux `.AppImage`, and a combined
    `SHA256SUMS` from the same tagged commit for the owner to publish and host.

### 0.3 Owner Hardware & Environment
* **Dev PC:** Windows 11 with an NVIDIA RTX 5090. Working copy at `C:\Users\sbrel\Documents\SH-Downpour`.
* **Linux / Steam Deck Testing:** No local Linux PC, WSL, or Steam Deck on the dev machine. Linux builds,
  host-only tests, and AppImage packaging run in a cloud container (Ubuntu 24.04).
* **Workflow Split:** On-PC sessions handle Windows builds, GPU/RT captures, and live game verification;
  cloud sessions handle Linux builds, AppImage packaging, and static reviews.

---

## 1. Project Overview & Target Architecture

* **Project Goal:** A native x86-64 PC port of the Xbox 360 title **Silent Hill: Downpour** using static recompilation
  (zero runtime CPU emulation).
* **Modern Feature Set:**
  * **Rendering Backends:** Direct3D 12 and Vulkan behind a single RHI, HDR10, unlocked frame rate,
    ultrawide (Hor+), and true 16:10 (Vert+).
  * **Upscaling & Latency:** NVIDIA DLSS (SR, DLAA, RR, FG / Multi-FG up to 6x), AMD FSR (SR, FG, Ray
    Regeneration), Intel XeSS (SR, FG), Dynamic Resolution Scaling (DRS), and NVIDIA Reflex / AMD
    Anti-Lag 2 / Intel XeLL.
  * **Ray Tracing & Path Tracing:** Hybrid RT (shadows, AO, reflections, GI), ReSTIR GI, multi-bounce path
    tracing, and DXR 1.2 (SER, OMM).
  * **Neural Rendering:** Neural Radiance Caching (NRC), Neural Texture Compression (NTC), SM 6.10 Linear
    Algebra (LinAlg), and an own-files DLSS 5 slot.
  * **In-Game Extras:** Photo Mode, Xbox 360-style achievement pop-ups and in-game list, and a native PC
    Settings menu (accessible from both the main menu and pause menu) with a Controls page.
  * **Platforms & Launcher:** Windows, Linux / Steam Deck support, and a themed Rust + Slint local
    builder/launcher (`.exe` + `.AppImage`).
* **Source Artifacts:** The owner's legally obtained Xbox 360 dump of Downpour (GOD container, `.iso`, or
  extracted `default.xex` + game data, plus optional Title Update `.xexp`).
  * **Title ID, Media ID, GOD folder name, file list, sizes, and SHA-256 hashes: TBD in Phase 0.** Read
    directly from the XEX header and dump; record in `docs/phase0.md` for launcher verification.
  * Decide in Phase 0 whether to target the base `default.xex` or a Title Update-patched executable, and
    pin that choice permanently.
* **Core Toolchain** *(re-check for newer releases at project start and record in `docs/third-party-licenses.md`)*:
  * **Build:** CMake 3.20+ (**3.30+ required when building NRD**), Ninja, Clang 18+ (`clang-cl` +
    `lld-link` on Windows; `clang++` on Linux), C++20/23, MSVC headers/libs + Windows SDK from VS Build
    Tools. **Never use MSVC `cl.exe` for `/recomp/`.**
  * **CPU Translation:** `XenonRecomp` / `XenonAnalyse` — fork `Sbreland18/XenonRecomp`. Branch `downpour`
    from `nfsmw` (which already carries the fixes in §12.1).
  * **Shader Translation:** `XenosRecomp` — fork `Sbreland18/XenosRecomp`. Branch `downpour` from
    `nfsmw` (legacy + native container readers, bare-microcode containers, runtime loop constants,
    depth exports, and shader-library prebuild).
  * **Graphics:** Direct3D 12 (Agility SDK 1.621.0+, DXC for SM 6.10, DXR 1.2) and **Vulkan from day one**
    (Vulkan-Headers, `volk`, VMA).
  * **Platform:** SDL3 (static submodule), XAudio2 on Windows / SDL audio elsewhere, FFmpeg (libavcodec
    WMA Pro / XMA decode only, LGPL), zlib, Dear ImGui.
  * **Upscaler / Latency / RT SDKs:** NVIDIA Streamline, AMD FidelityFX SDK, Intel XeSS SDK, AMD Anti-Lag 2
    SDK, NVIDIA NRD, NVIDIA NRC SDK, LibNTC, DirectStorage. All fetched by `tools/fetch_sdks.py` into
    git-ignored folders, pinned by version and SHA-256.
  * **Launcher:** Rust (pinned in `launcher/rust-toolchain.toml`, per-user rustup, no admin), Slint
    (Royalty-free Desktop License 2.0, `AboutSlint` on the About screen), `Cargo.lock` committed.
  * **Linux Packaging:** `appimagetool` pinned to a numbered GitHub release (e.g., `1.9.1`), never `continuous`.
* **References:**
  * *UnleashedRecomp* (kernel shims, PPC context, RHI).
  * **Xenia** (ground truth for `xboxkrnl` / `xam` behavior, GPU registers, XMA, PM4 packets, return codes).
  * `NFSMostWanted-port` (reusable host runtime, §3).
  * **Longshot Launcher** (desktop launcher / local builder architecture).

---

## 2. Prime Directives (Non-Negotiable)

* **Never manually edit `/recomp/`.** All fixes go in `/patches/` hooks, `tools/config.toml`,
  `tools/switch_tables.toml`, or the recompiler fork.
* **Never hallucinate memory addresses, struct layouts, or kernel ordinals.** Verify every guest address,
  ordinal, and offset against Downpour's disassembly, `ppc_func_mapping.cpp`, or runtime logs. **An
  address from a prior port is never evidence.** Quote Downpour's own PowerPC instructions above every hook.
* **No silent stubs—and no stubs that "succeed" without filling outputs.**
  * Unimplemented imports log their name, ordinal, `r3`–`r8`, and `ctx.lr`.
  * A success-returning stub must populate every output parameter the caller reads; otherwise return
    Xenia's exact failure code.
  * Intentional no-ops must carry `// VERIFIED_NOOP:` explaining why.
* **Preserve baseline rasterization.** `/runtime/rt/` stays strictly decoupled from `/runtime/gpu/`. Every
  RT/neural feature is **off by default** behind its own `graphics.ini` key; a raster-only run must log
  zero BLAS, TLAS, NRD, or NRC work.
* **Respect the RHI boundary.** D3D12 calls stay in `/runtime/gpu/d3d12/`; Vulkan calls stay in
  `/runtime/gpu/vulkan/`.
* **Never distribute copyrighted game assets.** Keep git-ignored: `source/`, `*.xex`, `*.xexp`, `*.iso`,
  `Data####`, game archives, movies, `recomp/generated/`, edited UI packages, mods built from game data,
  and raw captures (`build/`). Verify `git status` and `git ls-files` before every push.
* **Ask before new downloads, installs, or external actions** (see §0.1). Nothing installed may require
  admin rights.
* **Original assets only.** Icons, UI sounds, and launcher themes are created specifically for the port
  (e.g., procedural geometry in `tools/icon/make_icon.py`).
* **Scratch folders for every test run.** Always pass scratch `--config-dir`, `--save-dir`, and
  `--mods-dir` paths during automated tests. Never touch the owner's real profile, Start Menu, or Steam
  shortcuts unless the owner is explicitly running that test.

---

## 3. Starting Point: What Carries Over

Bootstrap the repository by copying `NFSMostWanted-port` **without** `patches/`, `recomp/generated/`,
`source/`, `docs/`, game-specific `tools/` data (`config.toml`, `switch_tables.toml`), and the launcher's
file manifest. Rename all targets, CMake macros, and binaries to `Downpour*` / `DOWNPOUR_*`. Generate a new
icon badge and set the Downpour window title before the first windowed run.

| Area | Status for Downpour |
| :--- | :--- |
| Guest memory, PPC context, runner, crash handler, logging, host OS layer (Windows + POSIX) | **Reuse as-is** |
| `xboxkrnl` / `xam` shims, `imports.cpp` | **Reuse, re-audit.** Regenerate `import_table.inc` via `tools/gen_import_stubs.py`; run full stub audit (§7.3) |
| Offline networking (`kernel_net.cpp`: loopback virtual LAN, XNet / session calls) | **Reuse**; re-derive the multiplayer menu patch |
| VFS (case-insensitive, per-component joins on all OSes), saves, rolling backups, `/mods/` layer | **Reuse**; re-verify device paths and save container layout |
| Clean-room LZX (`XMemDecompress`) / zlib archive decoders | **Reuse** if Downpour uses compatible compression; otherwise add Downpour's archive reader |
| PM4 command processor, eDRAM, resolves, predicated tiling, MSAA clear scaling, no-EXEC VS skip, GPU kick on ring write | **Reuse, re-verify** against Downpour's render passes and formats |
| RHI, D3D12, Vulkan (present wait), presenter, HDR10, pipeline caches, shader prebuild | **Reuse as-is** |
| Upscalers, frame generation, Reflex / Anti-Lag 2 / XeLL, DRS, presets, capability tiers, perf overlay | **Reuse as-is**; scene inputs (camera, HUD-less color) are game-specific |
| Scene buffers, element masks, camera capture | **Re-derive** camera hook and "where HUD starts" boundary |
| RT scene, lights, denoisers, NRC, LinAlg, NTC, material overrides, DirectStorage | **Reuse code**; **re-derive** light capture and shadow/reflection hooks |
| XMA/XMA2 decoder (kernel + APU MMIO register path), spatial audio, dynamic range, focus mute | **Reuse, re-verify** register path, sample rates, and channel layouts |
| Input layer, bindings, glyphs, mouse aim | **Reuse input layer**; **re-derive** aim hook and bindings from Downpour's manual |
| Achievements (XDBF parse, store, pop-up, in-game list, pause-menu row) | **Reuse**; re-derive menu entry hooks |
| PC Settings / Controls / Achievements menus (port-drawn in Downpour's style) | **Reuse host UI**; re-derive menu entry points (XUI / Scaleform / custom) for both main menu and pause menu |
| Frame rate, widescreen, effect toggles, Photo Mode, focus pause, multiplayer menu | **Re-derive every hook**; reuse the host-side pattern |
| Analysis tools (`find_missed_tables.py`, `find_split_functions.py`, `switch_report.py`, `find_helpers.py`, `xref_addr.py`, `show_code.py`, `xex_info.py`, `god2iso.py`, `gdf_extract.py`, `bbuf.py`) | **Reuse as-is** |
| `tools/xex_unpack.py` (pure-Python XEX decrypt/decompress, byte-identical to XexTool) | **Reuse as-is** (works on Windows and Linux without XexTool) |
| `tools/fetch_sdks.py` (Linux-safe zip paths, per-SDK error summary, skips Windows-only on Linux) | **Reuse as-is** |
| Launcher (`/launcher/`) | **Reuse**; update file manifest + SHA-256s, title ID, branding, theme palette/copy, icon, and update remote |

---

## 4. Repository Structure

* **`/tools/`:** `XenonRecomp` / `XenosRecomp` submodules (branch `downpour`), `config.toml`,
  `switch_tables.toml`, `recomp.ps1`, `fetch_sdks.py`, extraction (`god2iso.py`, `gdf_extract.py`,
  `xex_unpack.py`), analysis scripts, `gen_import_stubs.py`, `build_vulkan_layers.py`, `icon/`.
* **`/recomp/`:** `CMakeLists.txt`. Generated code in `generated/` is git-ignored and **read-only**.
* **`/runtime/kernel/`:** `xboxkrnl`/`xam` shims, 4 GB guest memory, threads, VFS, saves, XMA, offline LAN,
  achievements, pause/clock stop, `port_config`, headless & windowed runners.
* **`/runtime/gpu/`:** RHI, PM4 processor, eDRAM, `d3d12/`, `vulkan/`, presenter, HDR, upscalers, frame
  generation, element masks, scene buffers, overlay, presets, caps, port-drawn menus.
* **`/runtime/rt/`:** BLAS/TLAS, lights, RT passes, ReSTIR, path tracing, denoisers, NRC, LinAlg, NTC,
  OMM, SER.
* **`/runtime/audio/`, `/runtime/input/`, `/runtime/thirdparty/`.**
* **`/patches/`:** One file per feature; each header names the guest functions and quotes Downpour's
  original PowerPC instructions.
* **`/mods/`:** Loose-file overrides, PBR material packs, `.ntc` textures.
* **`/launcher/`:** Rust + Slint launcher, `packaging/linux/make-appimage.sh`, `web/` download page.
* **`/docs/`:** `phase0.md`, `phaseN-*.md`, `phaseN-wrapup.md`, `open-items.md`, `recomp-status.md`,
  `project-notes.md`, `third-party-licenses.md`.

---

## 5. Build & Verification Commands

```bash
python tools/fetch_sdks.py                     # Pinned SDKs; Windows-only skipped on Linux
powershell tools/recomp.ps1                    # Rebuild fork + regenerate + unsupported-instruction count

# Windows (vcvars64.bat loaded, LLVM first on PATH)
cmake -B build/main -G Ninja -DCMAKE_C_COMPILER=clang-cl -DCMAKE_CXX_COMPILER=clang-cl -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build/main --parallel
cmake -B build/host -G Ninja -DCMAKE_C_COMPILER=clang-cl -DCMAKE_CXX_COMPILER=clang-cl -DCMAKE_BUILD_TYPE=RelWithDebInfo -DDOWNPOUR_HOST_ONLY=ON
cmake --build build/host --parallel

# Linux (Ubuntu 24.04: clang 18; cmake 3.28 builds everything except NRD, which requires cmake >= 3.30)
git submodule update --init --recursive
sudo apt install libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxfixes-dev \
  libxtst-dev libwayland-dev libxkbcommon-dev wayland-protocols libdecor-0-dev libasound2-dev libpulse-dev \
  libpipewire-0.3-dev libdrm-dev libgbm-dev libegl-dev libgl-dev libudev-dev libdbus-1-dev libvulkan-dev
cmake -B /tmp/downpour-host -G Ninja -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_BUILD_TYPE=RelWithDebInfo -DDOWNPOUR_HOST_ONLY=ON
cmake --build /tmp/downpour-host --parallel

ctest --test-dir build/main --output-on-failure  # Game-data tests exit 77 (skipped) without source/

cd launcher && cargo build --release --locked && cargo test --release --locked
APPIMAGETOOL=/path/to/appimagetool sh launcher/packaging/linux/make-appimage.sh   # Honours CARGO_TARGET_DIR
```

* `XenonRecomp` joins config paths **as text**—always use relative paths in `config.toml`.
* Keep build paths short (the launcher enforces a 110-character limit so object paths stay under 250).
* After editing the recomp PCH header, reconfigure or touch `cmake_pch.hxx` so CMake does not reuse a stale PCH.
* **Run the Linux host-only build in the cloud at every phase** (§10), using `/tmp/...` outside the repo.
* **Linux launcher runtime dependency:** `libxkbcommon-x11` (`libxkbcommon-x11-0` on Debian/Ubuntu); Slint's
  `winit` backend panics at startup without it.

---

## 6. Phase 0 — Extraction & Static Recompilation

* **Pipeline:**
  1. Convert GOD package to GDF image (`god2iso.py`; verify sector-offset flag).
  2. Extract disc files (`gdf_extract.py`).
  3. Apply optional Title Update `.xexp` patch if targeting a TU build.
  4. Decrypt/decompress `default.xex` using `tools/xex_unpack.py` (cross-platform) or `XexTool -e u -c u`.
* **Record in `docs/phase0.md`:**
  * Sizes and SHA-256 of every dump file, base `default.xex`, any TU `.xexp`, and `default_unpacked.xex`.
  * Title ID, Media ID, version, build timestamp, load address, entry point, image size, TLS slots, stack size.
  * Import libraries with record counts and versions, XDK static libraries, and disc contents.
* **Early Checks (⚠ RE-VERIFY):**
  * **XDK Version & Middleware:** Identify D3D version, XAudio vs. XAudio2, movie codec (Bink, WMV9, Sofdec),
    UI middleware (XUI, Scaleform GFx, custom), and archive format (zlib, LZX, Unreal UPK, etc.).
  * **Unoptimised & Exception Code:** Unoptimised functions without `.pdata` (e.g., zlib) and
    exception-flagged functions (`__C_specific_handler` scope tables) can trip the analyzer. Add
    `invalid_instructions` for zero runs and 8-byte handler words in `config.toml`.
* **Static Analysis Burn-Down:** Run `XenonAnalyse` → `switch_tables.toml`, then iterate analysis scripts
  until every count hits **0**: unsupported instructions, switch errors, missed jump tables, split
  functions, and `// ERROR` lines.
* **Done When:** `XenonRecomp` exits 0 with all-zero error counts, `DownpourRecomp` builds with 0 errors / 0
  warnings, and both Windows and Linux host-only builds + `ctest` pass. Log counts in `docs/recomp-status.md`.

---

## 7. Phases 1–3 — Boot, First Frame, Playable

### 7.1 Headless Boot (Phase 1)
* **Runner:** `DownpourHeadless [xex] --log --timeout`. Exit codes: `2` crash, `3` unmapped indirect call
  (range-check calls outside code so calling `0` exits `3`, not a crash), `4` watchdog, `5` bugcheck.
* **Usual Blockers:** Virtual/physical allocators writing out-params; critical sections (incl. spin-count);
  semaphores, mutants, timers, multi-object waits, `KeResumeThread`, `NtDuplicateObject`; per-thread TLS
  (**PCR + 0 must point to a valid per-thread TLS block**); `KeQueryPerformanceFrequency` = host TSC rate;
  VFS & `NtQueryDirectoryFile`; `ExCreateThread` flag `0x80`; `KeTimeStampBundle`; Vd\* + null GPU handling
  `COND_WRITE`, `REG_RMW`, `REG_TO_MEM`, `EVENT_WRITE(_EXT)`, `WAIT_REG_MEM`, bin mask/select; 60 Hz vblank.
* **Known Traps:**
  * `VdSwap` must populate every dword reserved by the caller.
  * Predicated-tiling packets execute only when `(bin_mask & bin_select) != 0`.
  * `VdIsHSIOTrainingSucceeded` must return `1`.
  * `XamNotifyCreateListener` must return a real listener handle (returning `0` kills online/service threads).
* **Tests:** `boot_reaches_main_loop`, `boot_reaches_front_end`.

### 7.2 First Frame (Phase 2)
* **Setup:** Windowed SDL3 runner; D3D12 **and** Vulkan (**debug new game-specific render passes on D3D12
  first, then verify Vulkan parity per milestone**, 0 validation messages); swap packet (`PM4_XE_SWAP`);
  scissored tiles; resolves at true tiled base; depth resolves packed as D24S8 (sampleable as `k_24_8`).
* **Shaders (⚠ RE-VERIFY):** Identify container format (legacy `0x102A0E0x`, native `0x102A11xx`, or bare
  microcode via `IM_LOAD`). Prebuild from Downpour's shader library if present (target: 0 failed variants).
* **Universal Xenos Register Traps:** `PA_CL_VTE_CNTL.vtx_w0_fmt`; `VGT_INDX_OFFSET`; `tex_coord_denorm`;
  alpha blend `*_COLOR` → `*_ALPHA`; stencil via `RB_DEPTHCONTROL` / `RB_STENCILREFMASK`; runtime loop
  constants (`i16`–`i31`).
* **Rendering Traps:**
  * **eDRAM clears through different MSAA views** of the same rows must be scaled by sample pitch.
  * **Skip vertex shaders with no control-flow `EXEC`** (they emit nothing and waste a pipeline).
  * Prove every rendering hypothesis with draw/resolve dumps before patching.
* **Tests:** `windowed_presents_swaps`, `title_screen_renders`, `level_renders`, and `level_renders_vulkan`
  (`--check-frame`, `--check-min-colours`, `--check-min-lit`).

### 7.3 Playable (Phase 3)
* **Input:** SDL3 input merged into user 0 (KB+M + gamepad); `bindings.ini`.
  * **Defaults come from Downpour's manual** (ask the owner early).
  * Mouse aim adds a direct turn delta to the right stick so native zoom, injury, and pitch limits remain intact.
  * Audit special mechanics (minigames, weapon/tool wheels, QTEs, dual-trigger combat, tutorial input gates).
* **Audio:** Drive XMA/XMA2 through **both** kernel calls and **APU MMIO registers** (`patches/xma_apu.cpp`).
  Wrap each XMA frame as a WMA Pro packet for FFmpeg. Enable spatial output, dynamic-range presets, and mute
  on focus loss. **⚠ RE-VERIFY** XMA vs. XMA2, XAudio vs. XAudio2, sample rates, channel layouts, and movie
  codecs (Bink, WMV9, etc.).
* **Saves & `/mods/`:** Portable save folder with rolling backups. Hook Downpour's archive lookup so
  `<mods>\<path>` overrides packaged files (**⚠ RE-VERIFY** archive format and compression).
* **Stub Audit:** Run from boot through menus, gameplay, and a hosted offline match until **0 stubs** are hit.
* **Multiplayer:** Implement offline System Link LAN (§0.2.1), clean Xbox LIVE from the menu (§0.2.2), and
  assess bots (§0.2.3). Unhandled network calls fail as Xenia fails them; no menu may hang.

---

## 8. Phase 4 — PC Modernization & QoL

* **Unlocked Frame Rate (On by Default):** Locate frame limiter and GPU swap interval. Expose
  `UnlockFrameRate`, `FrameRateLimit`, `VSync`. **Audit fixed ticks:** physics, animation, AI, scripts,
  cutscenes, input repeat, and minigames; verify game clock tracks real time accurately.
* **Widescreen (`AspectRatio = auto`):** Hor+ above 16:9, Vert+ at 16:10. Center UI, clip HUD movies/layers
  to their stage scissor so off-screen elements do not leak at 21:9, and check full-screen damage/blood
  overlays in combat.
* **Display:** HDR10 with calibration page, borderless, VRR/tearing, background FPS cap, pause on focus loss.
* **Native Menus (Main Menu & Pause Menu):** PC Settings (Display / Graphics / Ray Tracing / Effects /
  Audio / Controls / Achievements) reachable from **both the main menu Options and the in-game pause menu**,
  including the Controls page (§0.2.4), pause-menu Achievements row (§0.2.5), and full mouse pointing
  (§0.2.6). Every PC setting added in Phase 4 must have a live row in both menus. **⚠ RE-VERIFY** UI
  middleware (XUI scene cloning vs. Scaleform/custom hash-gated in-memory edits).
* **Shader Prebuild:** `--prebuild-shaders` from Downpour's shader library (0 failed variants).
* **Effect Toggles:** Only expose toggles for post-processing effects Downpour actually implements (e.g.,
  head bob, camera shake, motion blur, bloom, DOF, film grain, chromatic aberration, letterbox).
* **Achievements:** Parse XDBF/SPA from `default.xex` (icons, titles, descriptions, gamerscore); persist
  `achievements.json` via temp-file-and-rename; Xbox 360-style themed pop-up + in-game list.
* **Scene Buffers, Jitter, Upscalers, DRS, Low Latency, Frame Gen:** Reuse host pipeline; derive camera
  hook from Downpour's matrices; pause Frame Generation on frames lacking a 3D scene.
* **Performance:** Wake the command processor on ring writes; profile draw translation in heavy combat areas.
* **Accessibility:** Colorblind filters, Xbox/PlayStation prompts, subtitle sizing (where hookable), and
  hold-vs-toggle only for actions that exist (verified with a real controller).

---

## 9. Phase 5 — Ray Tracing, Path Tracing & Neural Rendering

* **Lights First:** Capture every light type from Downpour's disassembly/GPU and prove it with `--rt-view lights`
  before enabling any RT pass. Determine which lights are baked vs. dynamic.
* **Geometry:** Per-frame BLAS + static geometry cache; instance masks (opaque, alpha-tested, cached,
  viewmodel/emissive if separable); verify alignment against the raster frame.
* **Hybrid RT & Path Tracing:** `RtShadows`, `RtAo`, `RtReflections`, `RtGi`, then **ReSTIR GI** and
  multi-bounce **path tracing** (`RtPathTracing`, `RtBounces`). Add ReSTIR DI only if scenes have high
  dynamic light density.
* **Denoisers:** NRD ReBLUR / SIGMA, DLSS Ray Reconstruction (with albedo, roughness, hit-distance guides;
  **no blur before RR**), and FSR Ray Regeneration on RX 9000. Verify zero haze with native-res upscalers.
* **DXR 1.2:** Measure SER and OMM performance on real scenes; keep off by default unless they measurably help.
* **Neural Rendering:**
  * **NRC:** Verify full-speed inference; keep out of default presets unless it visibly improves the image.
  * **NTC:** `.ntc` overrides + BC7 re-encode; report backend support honestly.
  * **SM 6.10 LinAlg:** Compile and gate self-test. Running requires a supporting driver (record rollback
    path and get owner approval before any driver change).
* **Photo Mode (§0.2.12):** Camera, viewmodel, and HUD hooks (`F9` / `Back + RS`). If a hook is missing,
  refuse cleanly with a log line rather than freezing the game.
* **GPU Debug Markers:** Verify zero unmarked GPU work outside `PIXScopedEvent` / `vkCmdBeginDebugUtilsLabelEXT`.
* **Capability Tiers & Presets:** Auto / Ultra / High / Medium / Low / Steam Deck / Custom + `--simulate-gpu`.
* **PC Settings Ray Tracing Page — Main Menu & Pause Menu (§0.2.11):** Every Phase 5 feature (`RtShadows`,
  `RtAo`, `RtReflections`, `RtGi`, `RtRestir`, `RtPathTracing`, `RtBounces`, Denoiser / Ray Reconstruction /
  Ray Regeneration, DXR 1.2 `RtSer` / `OpacityMicromaps`, `NRC`, `NTC` / `NeuralTexturesBc7`, SM 6.10
  LinAlg, and DLSS 5 status) **must have its own dedicated row in the PC Settings menu, accessible from
  both the main menu and the in-game pause menu**. Grey out unsupported or parent-disabled rows with a
  clear one-line reason; never leave any Phase 5 feature as `.ini`-only. Test toggling each setting live
  from both menus before marking Phase 5 complete.
* **DLSS 5:** Own-files `dlss5\` slot only; never guess an unpublished API.

---

## 10. Phase 6 — Linux & Steam Deck

* **Cross-Platform XEX Unpacker:** Maintain `tools/xex_unpack.py` with a `ctest` verifying byte-identical
  output against `XexTool`.
* **Linux Host-Only Build in the Cloud (Every Phase):** Report distro, Clang/CMake versions, SDK STATUS
  lines, 0 warnings, `ctest` results, and `-Wall -Wextra` first-party cleanliness.
* **Known Linux Pitfalls to Avoid:**
  * Guest paths with `\` separators: split per component and resolve case-insensitively off Windows.
  * Zip entries with `\` in fetched SDK archives.
  * NRD's CMake 3.30 floor: detect CMake version and skip NRD cleanly with a status message if older.
  * `dxc-linux` `.so` lookup: use an `LD_LIBRARY_PATH` wrapper if `$ORIGIN/../lib` RPATH fails.
* **Vulkan & POSIX Runtime:** Present-wait pacing (`VK_KHR_present_id` / `present_wait`), SDL audio,
  `memfd` guest memory, POSIX signal crash handler, and HDR10 when offered by the compositor.
* **Steam Deck Preset:** Auto-selected on Deck APU (Vulkan, 16:10, 60 fps, no RT; native 1280x800 if
  pinned upscaler SDKs are Windows-only).

---

## 11. Phase 7 — Launcher, Local Builder & Installer

* **Theme:** Design a custom palette, typography (system fonts only—never ship proprietary fonts), optional
  grain/scanlines with a **Reduced Motion / High Contrast** toggle, and synthesized muteable UI sounds
  matching Downpour's aesthetic.
* **Intake Workflow:**
  1. **Hardware Diagnostic:** D3D12 / DXR / tier on Windows; Vulkan 1.3 + ray queries on Linux (`ash`).
  2. **Locate Game Files:** Scan `Downloads` / `Desktop` / `Documents`; accept GOD package, ISO, or folder
     (plus optional TU `.xexp` slot if pinned in Phase 0); verify SHA-256 against Downpour's manifest;
     check measured free disk space.
  3. **Build & Launch:** Pre-flight → extract → optional TU patch + unpack (`xex_unpack.py`) → build
     `XenonRecomp` → recompile → configure → compile → shader prep (each step with progress bar, status
     note, log, and cancel button). Launch passes `--config-dir`, `--save-dir`, and `--mods-dir`.
* **Platform Features:** Per-user Install (no admin, shortcuts) or Run Portable; clean Uninstall (keep or
  remove profiles); Profiles; opt-in upscaler modules; DLSS 5 slot; Mods tab (drag-and-drop, load order);
  **Add to Steam** (Steam closed, `shortcuts.vdf` backed up); Save All Logs (`.zip`); Stable (`v*`) /
  Nightly updates; Linux local builder (`clang`, CMake, Ninja, `python3`).
* **Web Download Page (`launcher/web/`):** OS-aware download buttons, `SHA256SUMS`, unsigned-binary
  guidance, "bring your own copy" notice, and Linux `libxkbcommon-x11` requirement note.
* **Release (`v0.1.0`, Owner-Approved):** Build Windows `.exe` and Linux `.AppImage` from the **same tagged
  commit**, generate one combined `SHA256SUMS`, smoke-test the AppImage under `Xvfb`, and hand off to the
  owner to publish.

---

## 11A. Phase 8 — Complete Native C++ Reconstruction

**Goal.** Replace all recompiled game and engine logic with readable, maintainable C++20/23. Use the
playable Phase 7 build as the behavioral reference. The Phase 7 release remains a milestone. Phase 8
is complete only when the full game builds and runs independently of the Xbox 360 CPU translation
and compatibility layers.

Keep `/recomp/` read-only (§2). Write the replacement code in `/native/` and reuse verified PC code
from `/runtime/` where it has no guest dependencies. Keep the reference build available separately for
comparisons. The guest memory and patching rules in §§13–14 still apply to that build and to any
temporary migration code. All approval and distribution rules remain in force (§§0.1 and 2).

### 11A.1 Establish the Reference

1. Record the Phase 7 commit, game version, configuration, test saves, input sequences, and known defects
   in `docs/phase8-baseline.md`. Check uncertain behavior against the original game. Document intentional
   PC improvements so tests preserve them.
2. Track every game and engine subsystem in `docs/phase8-coverage.md`. Map the original functions and
   data they use to their native replacements, tests, remaining dependencies, and verification status.
   Account for shared routines, indirect calls, and code reached only in later levels or alternate modes.
3. Define repeatable tests before replacing each subsystem. Fix the starting state, random seed, and
   simulation tick where possible. Record expected results and justify any timing or floating-point
   tolerances before comparing runs.

### 11A.2 Replace One Subsystem at a Time

1. Reconstruct named classes, structures, enums, functions, and interfaces from verified behavior. Use
   typed data, explicit ownership, and RAII. Keep byte-order conversion and packed layouts at file and
   serialization boundaries. Renaming generated functions or copying register operations into C++ does
   not count as reconstruction.
2. Work in dependency order. Cover memory and resource management, file access, threading and timing,
   world and entity state, physics and collision, animation, AI, gameplay, scripting, camera, rendering,
   audio, input, UI, saves, achievements, and applicable multiplayer systems. Include title-specific
   systems discovered during the audit.
3. Replace Xbox kernel and service calls with native PC implementations. Move the renderer to direct
   use of the existing graphics abstraction for D3D12 and Vulkan. Eliminate reliance on Xbox GPU command
   processing. Convert address-based patches into named C++ calls and preserve the PC settings and
   enhancements from earlier phases.
4. Run the same scenarios against both implementations. Compare game state at fixed ticks, event order,
   save/load results, and relevant frame or audio captures. Investigate differences and add regression
   tests before switching callers to the native implementation. Record the evidence in the coverage log.
5. Remove each temporary bridge after its last caller migrates. During development, log and count any
   fallback to translated code. A fallback keeps the affected subsystem open.

### 11A.3 Prove the Final Build Is Independent

* **Build from a clean checkout.** Build the full native game on Windows and Linux with the reference
  target disabled and the CPU recompiler, generated PowerPC sources, and original Xbox executable
  absent. Inspect build dependencies and link maps. A host-only build does not satisfy this check.
* **Run without the reference.** Launch through the normal launcher using prepared, owner-supplied game
  assets. The native path must neither invoke the CPU recompiler nor load Xbox executable code. Verify
  that it uses no PowerPC register context, guest address space, Xbox kernel shims, address-based hooks,
  or fallback to the reference build. Asset preparation may remain separate. Retain the Rust launcher,
  shaders, and native third-party libraries specified in earlier phases.
* **Verify the whole game.** Test progression from start to finish, late-game saves, level transitions,
  alternate modes, and applicable multiplayer. Recheck PC features on both graphics backends, including
  input, menus, frame pacing, and save compatibility. Record hardware, commands, results, and any gaps.
* **Close the audit.** Account for every entry in the coverage log. Require zero unresolved game logic,
  zero guest dependencies in the native target, and passing regression tests. Document the clean build,
  runtime checks, and parity results in `docs/phase8-wrapup.md`. Keep Phase 8 open if required checks
  are blocked, skipped, or unverified.

---

## 12. Lessons Learned From Prior Ports

### 12.1 Recompiler
* **Fork Fixes (already on `nfsmw`):** Skip zero `.pdata` entries; `bso`/`bns`/`bsolr`/`bnslr`;
  VMX integer ops, `stfsu`, `mulhd(u)`; analyzer follows known jump tables; `bdzlr`/`bdnzlr` treated as
  conditional returns; unoptimised code and exception scope table handling. Prefer generic fork fixes over
  per-function config entries.
* **VMX Byte Order:** VMX registers are stored byte-reversed; packs and octet shifts require care.

### 12.2 Kernel & Runtime
* **Stubs:** Success-returning stubs that leave outputs unwritten corrupt memory far from the call—use
  `--watch ADDR`. `RtlNtStatusToDosError` must be real.
* **Clean Exit:** Exit with `TerminateProcess` (`Kernel::EndProcess`), never `ExitProcess`, to avoid DLL
  detach crashes (DLSS, validation layers) while guest threads are alive. Flush caches in an exit hook.
* **Atomic Persistence:** Flush logs per line; write `.ini` files whole; write JSON stores via
  temp-file-and-rename.
* **Null Pointers:** Leaving guest page 0 mapped hides null-pointer dereferences; consider unmapping it.

### 12.3 GPU
* **Check Registers First:** Most black or smeared geometry stems from register misreads—cross-check
  Xenia's `registers.h` before blaming translated shaders.
* **Diagnostic Flags First:** Build `--trace-draws`, `--show-resolve`, `--show-draw`, and `--shader-dump` early.
* **D3D12 Debug Layer:** Match optimized clear values (ID 820); use `CheckFeatureSupport1` under Agility SDK (ID 989).
* **Streamline Queue:** FSR / XeSS frame generation require the native command queue (`slGetNativeInterface`)
  when Streamline is loaded.

### 12.4 Process
* **Scripted Input:** Repeat runs if disturbed; always return control to the real pad when finished.
  `keybd_event` arrow keys require `KEYEVENTF_EXTENDEDKEY`.
* **Measure Before Building:** Profile before adding DirectStorage, SER, or NRC to default presets.
* **No Guessing:** Never guess unpublished APIs (DLSS 5) or controls the game does not have.
* **Cloud Network Limits:** Cloud containers may block GitHub archive URLs or vendor CDNs. Use `git fetch`
  of pinned commits for local tests; never fake archive checksums with `git archive`.

---

## 13. C++ & Guest Memory Conventions

* **Endianness:** Use `be<T>` / `PPC_LOAD_*` / `PPC_STORE_*`. Never dereference raw native pointers into
  guest memory.
* **Pointers:** Translate via `GuestToHost<T>(addr)` and check for `0`. Never store 64-bit host pointers in
  guest structs—use `uint32_t` handle tables.
* **Structs:** `#pragma pack(push, 1)` (or matching `alignas`) + `static_assert(sizeof(...) == N)` for all
  guest-mirroring structs.
* **Resources:** RAII (`std::unique_ptr`, `ComPtr`, Vulkan wrappers) for all host resources.
* **Naming:** Host code uses `PascalCase` types/functions, `snake_case` locals, and `m_` members. Kernel
  shims match exact Xbox 360 symbol names.

---

## 14. Patching, Graphics & Debugging Standards

* **Hooks:** Use `PPC_HOOK(0x82XXXXXX, Name)` or mid-function hooks in `config.toml`; quote Downpour's
  original instructions and reason; log once under `LOG_PATCH`; back every player-facing enhancement with
  an `.ini` key **and** a PC Settings row accessible from both the main menu and the pause menu.
* **UI Edits:** In-memory UI edits must be hash-gated and cleanly restored when disabled.
* **Markers & Shaders:** Wrap every pass/dispatch in GPU debug markers; never hand-edit translated shaders;
  register every new pipeline with the startup cache.
* **RT Validation:** Verify camera jitter, previous-frame transforms, and masks via `--scene-view` and
  `--rt-view` before tuning lighting or denoisers.
* **Logging & Crashes:** Use `LOG_KERNEL/GPU/RT/AUDIO/PATCH` × `TRACE/INFO/WARN/ERROR`. On crash, capture
  guest address, `ctx.lr`, function, registers, and preceding imports; fix root causes, never null-check
  band-aids.
* **Standard Runner Flags:**
  * Memory: `--dump`, `--watch`, `--trace-call`;
  * Exits: `--exit-after-swaps`, `--exit-on-open`;
  * Input/Draws: `--press`, `--trace-draws`, `--show-resolve`, `--show-draw`, `--shader-dump`;
  * Checks: `--check-frame`, `--check-min-colours`, `--check-min-lit`, `--check-audio`;
  * Views: `--scene-view`, `--rt-view`, `--jitter`;
  * GPU: `--gpu-validation`, `--simulate-gpu`, `--caps`, `--prebuild-shaders`;
  * Output: `--capture-output`, `--fg-generated-only`, `--mute`;
  * Folders: `--config-dir`, `--save-dir`, `--mods-dir`, `--game-dir`.

---

## 15. Engine & Title Risk Register (⚠ RE-VERIFY for Downpour)

| Area | Common Xbox 360 Patterns | What to Verify in Downpour |
| :--- | :--- | :--- |
| XDK / Imports | Early (2005–06) vs. mid/late (2007–13) XDKs | XDK version, XAudio vs. XAudio2, Live / session APIs |
| Shader Containers | Legacy `0x102A0E0x`, native `0x102A11xx`, bare microcode | Container format; shader library for prebuild |
| UI Middleware | XUI (`.xzp`), Scaleform GFx (`.swf`/`.gfx`), custom | UI system; how to inject PC Settings & Controls rows into both main menu and pause menu |
| Archives | `LTAR`/zlib, `.Arch02`/LZX, Unreal `.upk`, custom | Container format, compression, lookup function |
| Render Passes | 720p (or sub-720p), 2x–4x MSAA, 2–3 tile predicated tiling | Resolution, MSAA, tile count, forward vs. deferred, post chain |
| Lighting | Dynamic point/spot/projector, baked lightmaps, shadow maps/volumes | Light types, dynamic vs. baked ratio, ReSTIR DI value |
| Frame Limiter | Config `MaxFPS`, `Sleep` loop, GPU vblank interval | Limiter location, fixed ticks, physics/combo/minigame timing |
| Audio | XMA / XMA2 (kernel API and/or APU MMIO registers) | Codec, register path, sample rates, 5.1 vs. stereo |
| Movies | WMV9, Bink (`.bik`), Sofdec | Codec, decoder threads, audio/video clock sync |
| Multiplayer | None, System Link, Xbox LIVE | Offline LAN support, menu cleanup, bot feasibility |
| Achievements | Embedded XDBF/SPA in `default.xex` | Count, icons, online-only achievements |
| Input | Standard shooter/action, minigames, radial wheels | Special schemes, tutorial input gates, hold-vs-toggle |

---

## 16. Open Items & Stretch Goals (Try When Hardware Allows)

* **Linux / Steam Deck:** Live game run on Linux and Steam Deck hardware, Linux upscalers, Vulkan frame
  generation, HDR on Linux, and macOS (MoltenVK transform-feedback workaround).
* **Hardware & Drivers:** SM 6.10 LinAlg self-test (supporting driver); AMD-only paths (Anti-Lag 2, FSR 4,
  Ray Regeneration); Intel-only paths (XeSS on XMX, XeLL).
* **Rendering:** NTC on Vulkan and non-NVIDIA GPUs; per-tile eDRAM model; draws through mismatched MSAA
  views; depth-resolve stencil byte.
* **Gameplay & Multiplayer:** Two-instance System Link joining (`XNetQosLookup` + shared local LAN), guest
  C++ exception dispatch to `catch` blocks, and multiplayer AI bots.
* **Accessibility & Tooling:** Subtitle sizing, hold-vs-toggle, WPA profiling of draw translation,
  `fetch_sdks.py` git-fetch fallback, code signing, and download-page hosting.

---

## 17. Phased Roadmap

Work one phase at a time; write each phase's wrap-up page, then proceed straight to the next phase (§0.1).

0. **Tooling & Extraction:** Dump verified and hashed, fork branches created, all-zero analysis counts,
   clean static library, Windows + Linux host-only builds and `ctest` passing.
1. **Headless Boot:** Main loop and front end reached; boot `ctest`s passing.
2. **First Frame:** Title screen and first level rendering on D3D12 and Vulkan (debugged on D3D12 first,
   Vulkan parity verified per milestone); render `ctest`s passing.
3. **Playable:** Manual-based input, XMA audio + spatial, saves & `/mods/`, complete stub audit, offline
   System Link LAN + clean multiplayer menu, stable through opening levels.
4. **PC Modernization & QoL:** §8, including native PC Settings / Controls / Achievements menus (accessible
   from both the main menu and pause menu) and mouse pointing.
5. **RT, Path Tracing & Neural Rendering:** §9, including live PC Settings options for every Phase 5 feature
   in both the main menu and pause menu, plus Photo Mode.
6. **Linux & Steam Deck:** §10.
7. **Launcher & Release:** §11, culminating in `v0.1.0` (`.exe` + `.AppImage` + `SHA256SUMS`) for the owner.
8. **Complete Native C++ Reconstruction:** §11A. Replace all recompiled game and engine logic, verify
   behavior against the reference, and prove the full PC game builds and runs without Xbox CPU translation.

---

## 18. Documentation & Working Protocol

* **Phase Notes (`docs/phaseN-*.md`):** For each milestone, record *what it does*, *how* (guest functions +
  quoted instructions), **Verified** (exact command, log lines, numbers, hardware), and **Limits**.
* **Wrap-Ups (`docs/phaseN-wrapup.md`):** Item → state → location table, "Not done" list with reasons, and
  questions for the owner.
* **Project Docs:** `docs/open-items.md`, `docs/third-party-licenses.md` (every SDK/crate/tool with version,
  SHA-256, and license), and `docs/project-notes.md` (local toolchain paths, fork remotes, driver rollbacks).
* **Commits:** Scoped to one phase/milestone and named accordingly.

---

## 19. Definition of Done

For Phase 8, also satisfy every independence and gameplay check in §11A.3 before declaring the
reconstruction complete.

1. Clang `RelWithDebInfo` builds with **zero new warnings** across:
   * the full build;
   * the Windows host-only build;
   * the Linux host-only build;
   * the launcher (`cargo build` with zero warnings).
2. All `ctest` suites pass (plus `cargo test` for launcher changes).
3. Changes are scoped to a single milestone/phase.
4. Every player-facing PC setting added in the phase (especially Phase 5 RT/PT/neural features) has its own
   live option in the PC Settings menu accessible from **both the main menu and the pause menu**, verified
   in-game.
5. Concrete verification is recorded: exact command, log lines, test result, and for GPU work a capture
   from a named scene on named hardware with `--gpu-validation` showing zero new messages.
6. Every guest address added was verified in Downpour's own disassembly or logs.
7. Nothing copyrighted is staged, and no raw captures are tracked in git.