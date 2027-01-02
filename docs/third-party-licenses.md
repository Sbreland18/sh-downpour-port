# Third-party licenses (carried over from NFSMostWanted-port; re-check versions per phase)

Code from other projects that the port builds and links. Submodules under `runtime/thirdparty/`
and `tools/` are pinned to a commit; none of them is modified unless stated.

## FFmpeg (XMA and WMA sound, WMV3 video)

- Source: <https://github.com/FFmpeg/FFmpeg>, submodule `runtime/thirdparty/FFmpeg`, shallow,
  pinned to release tag `n9.1` (commit 74e4393595cf2b5857f0da925c4e0dd74ea306e5).
- License: GNU Lesser General Public License, version 2.1 or later (`COPYING.LGPLv2.1` and
  `LICENSE.md` in the submodule). Configured without any `--enable-gpl` or
  `--enable-nonfree` component, so the LGPL alone applies.
- What is built: only libavutil and libavcodec with the WMA 2, WMA Pro, XMA1, XMA2, VC-1 and WMV3
  (Windows Media Video 9) decoders (`runtime/thirdparty/ffmpeg_build/`, the configuration in `config/config.h`
  `FFMPEG_CONFIGURATION`). The sources are compiled unmodified into the static library
  `DOWNPOURFFmpeg` and linked into the runtime.
- LGPL obligations for anyone distributing a build: ship this notice and the LGPL text, offer
  the FFmpeg source of the pinned tag, and let users relink the program against a modified
  FFmpeg. The port's own source and build files (this repository) provide that: replace the
  submodule, re-run `runtime/thirdparty/ffmpeg_build/configure.cmd`, rebuild.
- Used by `runtime/audio/xma_codec.cpp` (see `docs/phase3-playable.md`, XMA decoding),
  `runtime/audio/wma_stream.cpp`, and `runtime/audio/film_stream.cpp` for the two video films of the
  native game.

## Dear ImGui (performance overlay)

- Source: <https://github.com/ocornut/imgui>, submodule `runtime/thirdparty/imgui`, shallow,
  pinned to release tag `v1.93.1` (commit 1ddd7ee13d12cf2663ca175141e38398fab39711).
- License: MIT (`LICENSE.txt` in the submodule). Ship its copyright and permission notice with
  binary builds.
- What is built: the core (`imgui.cpp`, `imgui_draw.cpp`, `imgui_tables.cpp`,
  `imgui_widgets.cpp`) as `DOWNPOURImGui`, and the D3D12 backend
  (`backends/imgui_impl_dx12.cpp`) as `DOWNPOURImGuiD3D12`, unmodified, with warnings off.
- Used by `runtime/gpu/perf_overlay.cpp` and the D3D12 device's overlay pass (see
  `docs/phase4-modern.md`, performance overlay).

## AMD FSR SDK (FidelityFX SDK): FSR upscaling, frame generation and Ray Regeneration

- Source: <https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK>, release `v2.4.0`
  (commit 7539ae8b6568ad29ed78a753404351daf3b5cca7), files under `Kits/FidelityFX/` fetched
  from that commit by `tools/fetch_sdks.py` into the git-ignored
  `runtime/thirdparty/fidelityfx/`, each checked against a pinned SHA-256. No sign-in or
  licence click-through is involved.
- Files: the FFX API headers (`api/include/ffx_api*.h(pp)`, `api/include/dx12/`,
  `api/include/vk/`), the
  upscaler headers (`upscalers/include/ffx_upscale.h(pp)`), the denoiser headers
  (`denoisers/include/ffx_denoiser.h(pp)`), and the AMD-signed binaries
  `signedbin/amd_fidelityfx_loader_dx12.dll`, `signedbin/amd_fidelityfx_upscaler_dx12.dll` and
  `signedbin/amd_fidelityfx_denoiser_dx12.dll`, and for the Vulkan backend
  `signedbin/amd_fidelityfx_loader_vk.dll` and `signedbin/amd_fidelityfx_upscaler_vk.dll`
  (about 36 MB; Spencer approved them on 2026-12-10) (Authenticode: Advanced Micro Devices).
  For FSR frame generation (approved 2026-12-11), the headers
  `framegeneration/include/ffx_framegeneration*.h(pp)` and
  `framegeneration/include/dx12/ffx_api_framegeneration_dx12.h(pp)` and
  `signedbin/amd_fidelityfx_framegeneration_dx12.dll` (30 MB, Authenticode: Advanced Micro
  Devices). All are
  copied next to the executable by the build. This release has no Vulkan denoiser, so FSR
  Ray Regeneration is D3D12 only.
- License: MIT. `Kits/FidelityFX/docs/license.md` (fetched with them) lists these files
  under its MIT section. The rest of the SDK, which is not used, is under AMD's binary-only
  licence in the same file. Ship the MIT notice with binary builds.
- Not in git: the binaries are fetched, as are the headers, so the repository holds only
  the script and its pinned hashes.
- Used by `runtime/gpu/d3d12/d3d12_upscaler_fsr.cpp` (see `docs/phase4-modern.md`, AMD FSR)
  and `runtime/gpu/d3d12/d3d12_ray_regeneration.cpp` (see `docs/phase5-rt.md`, FSR Ray
  Regeneration).

## Intel XeSS SDK: XeSS Super Resolution, Frame Generation and Xe Low Latency

- Source: <https://github.com/intel/xess>, release `v3.0.2` (commit
  8fe81bdbbaf00b3c1b733fd0d830c333dc84e6f0), files fetched from that commit by
  `tools/fetch_sdks.py` into the git-ignored `runtime/thirdparty/xess/`, each checked against
  a pinned SHA-256. No sign-in or licence click-through is involved.
- Files: `inc/xess/xess.h`, `xess_d3d12.h`, `xess_debug.h` and `xess_d3d12_debug.h`,
  `xess_vk.h` for the Vulkan backend (approved 2026-12-10), and the
  Intel-signed `bin/libxess.dll`, which the build copies next to the executable. For XeSS
  Frame Generation (approved 2026-12-11), `inc/xess_fg/xefg_swapchain*.h`, `inc/xell/xell*.h`
  and the Intel-signed `bin/libxess_fg.dll` (23 MB) and `bin/libxell.dll` (Xe Low Latency,
  which frame generation requires). Also `LICENSE.txt` and `third-party-programs.txt`.
- License: Intel Simplified Software License (Version October 2022), `LICENSE.txt`. Use and
  redistribution in binary form are allowed, without modification. Redistributions must
  reproduce the copyright notice and these terms. No reverse engineering is allowed, and
  Intel's name may not be used for endorsement. Third-party components inside it are listed
  in `third-party-programs.txt`.
- Used by `runtime/gpu/d3d12/d3d12_upscaler_xess.cpp` (see `docs/phase4-modern.md`, Intel
  XeSS).

## AMD Anti-Lag 2 SDK: low latency on AMD GPUs

- Source: <https://github.com/GPUOpen-LibrariesAndSDKs/AntiLag2-SDK>, release `v2.0.0a`
  (commit 390aa4a8c8655d0ae6e90079db2c85e103a96da3). `tools/fetch_sdks.py` fetches the files
  from that commit into the git-ignored `runtime/thirdparty/antilag2/`, each checked against a
  pinned SHA-256. No sign-in or licence click-through is involved.
- Files: `ffx_antilag2_dx12.h` (header-only; the implementation is in AMD's display driver,
  `amdxc64.dll`, which is not redistributed) and `LICENSE.txt`.
- License: MIT, Copyright (C) 2024 Advanced Micro Devices, Inc. Keep the copyright and
  permission notice with copies of the header.

## Microsoft DirectStorage: asynchronous reads of `/mods/` texture packs

- Source: NuGet package `Microsoft.Direct3D.DirectStorage` 1.4.0
  (<https://www.nuget.org/packages/Microsoft.Direct3D.DirectStorage/1.4.0>).
  `tools/fetch_sdks.py` downloads the `.nupkg` (a zip archive) from api.nuget.org, checks it
  against a pinned SHA-256, and keeps only the files below, each also pinned, in the
  git-ignored `runtime/thirdparty/directstorage/`. The package's nuspec says
  `requireLicenseAcceptance` is false; no sign-in or licence click-through is involved.
- Files: `native/include/dstorage.h`, `dstorageerr.h`, `native/lib/x64/dstorage.lib`,
  `native/bin/x64/dstorage.dll`, `dstoragecore.dll`, `LICENSE.txt`, `LICENSE-CODE.txt`,
  `NOTICES.txt`, `distributable_files.txt`. The build copies the two DLLs next to
  `DownpourRecomp.exe`; the game loads them at run time and starts without them.
- License: Microsoft Software License Terms for the DirectStorage SDK (`LICENSE.txt`).
  `dstorage.dll` and `dstoragecore.dll` are listed in `distributable_files.txt` and may be
  redistributed with an application that adds significant functionality, under the terms'
  distribution requirements (section 2). The headers are MIT (`LICENSE-CODE.txt`).
  Third-party notices: `NOTICES.txt`.

## Microsoft DirectX 12 Agility SDK: the D3D12 runtime with Shader Model 6.10

- Source: NuGet package `Microsoft.Direct3D.D3D12` 1.621.0
  (<https://www.nuget.org/packages/Microsoft.Direct3D.D3D12/1.621.0>). `tools/fetch_sdks.py`
  downloads the `.nupkg` from api.nuget.org, checks its pinned SHA-256 and keeps the files below,
  each pinned too, in the git-ignored `runtime/thirdparty/agility/`. The nuspec says
  `requireLicenseAcceptance` is false; no sign-in or click-through.
- Files: `build/native/bin/x64/D3D12Core.dll`, `d3d12SDKLayers.dll`,
  `build/native/include/d3d12.h` (reference only; the build uses the Windows SDK headers),
  `LICENSE.txt`, `LICENSE-CODE.txt`, `distributable files.txt`. The build copies the two DLLs
  into the `D3D12` folder next to `DownpourRecomp.exe`. `game_main.cpp` exports
  `D3D12SDKVersion` (621) and `D3D12SDKPath`, and `d3d12.dll` is delay-loaded, so
  graphics.ini `AgilitySdk = off` can still choose Windows's own runtime.
- License: Microsoft Software License Terms, Microsoft DirectX (`LICENSE.txt`). The files in
  `distributable files.txt` (`D3D12Core.dll`, `d3d12SDKLayers.dll`, `d3dconfig.exe`) may be
  redistributed with an application. The headers are MIT (`LICENSE-CODE.txt`).

## Microsoft DirectX Shader Compiler 1.10.2611: Shader Model 6.10 shaders (build time)

- Source: GitHub release v1.10.2611 of microsoft/DirectXShaderCompiler, asset
  `dxc_2026_11_26.zip`, checked against its pinned SHA-256 by `tools/fetch_sdks.py`. The members
  are kept in the git-ignored `runtime/thirdparty/dxc-1.10/`. No sign-in or click-through.
- Files: `bin/x64/dxc.exe`, `dxcompiler.dll`, `dxil.dll`, `LICENCE-MIT.txt`,
  `LICENSE-LLVM.txt`, `LICENSE-MS.txt`. It is used only at build time for the SM 6.10 shaders.
  The game's own shaders keep the DXC of the XenosRecomp submodule, so the picture is
  unchanged.
- License: Microsoft Software License Terms, DirectX Shader Compiler (`LICENSE-MS.txt`) for the
  binaries; MIT and the LLVM licence for the source.

## NVIDIA Streamline SDK: DLSS Super Resolution, Ray Reconstruction, Frame Generation (and Reflex)

- **Source.** <https://github.com/NVIDIA-RTX/Streamline>, release `v2.14.16`, tag commit
  625db07d4bca5abc67d781c42af7e7fb0761f1b6.
  - The archive comes from that release's GitHub page: `streamline-sdk-v2.14.16.zip`,
    276 MB, SHA-256 32041e51….
  - `tools/fetch_sdks.py` downloads it and checks it. It then keeps only the files below,
    each checked against a pinned SHA-256, in the git-ignored `runtime/thirdparty/streamline/`.
  - No sign-in is needed. The NVIDIA RTX SDKs License is accepted by use, which Spencer
    approved before the download.
- **Files.**
  - Headers: the `include/sl*.h` that the integration uses, with `sl_helpers_vk.h` for the
    Vulkan backend (approved 2026-12-10). The DLLs are the same for D3D12 and Vulkan.
  - NVIDIA-signed DLLs from `bin/x64/`: `sl.interposer.dll`, `sl.common.dll`,
    `sl.dlss.dll`, `sl.reflex.dll`, `sl.pcl.dll` and `nvngx_dlss.dll`, and for Ray
    Reconstruction `sl.dlss_d.dll` and `nvngx_dlssd.dll` (with the header `sl_dlss_d.h`), and
    for DLSS Frame Generation (approved 2026-12-11; RTX 40 and later) `sl.dlss_g.dll` and
    `nvngx_dlssg.dll` (with `sl_dlss_g.h`), from the same archive.
    The build copies those in use next to the executable.
  - Licence files: `license.txt`, `3rd-party-licenses.md`,
    `bin/x64/nvngx_dlss.license.txt` and `bin/x64/reflex.license.txt`.
- **Licences.**
  - Streamline (the headers, the interposer and common plugin) is under the MIT licence,
    `license.txt`.
  - The DLSS runtimes (`nvngx_dlss.dll`, `nvngx_dlssd.dll`, `nvngx_dlssg.dll`) and the DLSS / Reflex features are under the
    **NVIDIA RTX SDKs License** (`bin/x64/nvngx_dlss.license.txt`, `reflex.license.txt`).
    It is accepted by use, which affirms legal age and compliance with US export law. In
    brief:
    - Distribution: the SDK's runtime files may be redistributed in binary form, inside
      an application, unmodified.
    - Its security mechanisms must not be bypassed; the port checks the signatures and
      leaves them intact.
    - Open-source licensing: the SDK must not be used in a way that would make it subject
      to an open-source licence (this repository has none; the binaries are never
      committed).
    - Notification: NVIDIA must be told before a commercial release that uses DLSS
      (<https://developer.nvidia.com/sw-notification>).
    - Image quality: NVIDIA may ask for a public DLSS integration with quality problems to
      be fixed.
    - Trademarks: NVIDIA's marks may not be used without its approval.
- **Runtime behaviour.** Over-the-air updates are off (no `eAllowOTA`), so only these
  pinned DLLs run.
- **Used by.** `runtime/gpu/d3d12/d3d12_streamline.cpp`; see `docs/phase4-modern.md`,
  NVIDIA DLSS.

## NVIDIA Real-Time Denoisers (NRD): ReBLUR for the ray-traced GI

- **Source.** <https://github.com/NVIDIA-RTX/NRD>, tag `v4.18.0`, GitHub's source archive
  (`archive/refs/tags/v4.18.0.zip`, SHA-256 d9cb9476…). Its two build dependencies come as
  source archives too:
  - ShaderMake, <https://github.com/NVIDIA-RTX/ShaderMake>, commit 3f01623a (the one NRD
    v4.18.0 pins), SHA-256 becdd459….
  - MathLib, <https://github.com/NVIDIA-RTX/MathLib>, tag `v11`, SHA-256 33058c0f….
  - `tools/fetch_sdks.py` downloads and checks each archive and unpacks it whole into the
    git-ignored `runtime/thirdparty/nrd/` and `runtime/thirdparty/nrd-deps/`. No sign-in is
    needed; Spencer approved the download and the licence below.
- **Build.** The port's CMake builds NRD as a static library with clang-cl and Ninja, NRI off,
  DXIL shaders only, compiled by the Windows SDK's dxc (ShaderMake's own dxc download is
  turned off). Nothing from it is committed.
- **Licences.**
  - NRD: the **NVIDIA RTX SDKs License** (`runtime/thirdparty/nrd/LICENSE.txt`), the same
    licence as the DLSS runtime above, with the same terms in brief. NRD is source: what
    ships is the library built into the executable and its shaders.
  - ShaderMake (`LICENSE.txt`, plus `ThirdPartyLicenses.txt`) and MathLib (`LICENSE.txt`):
    MIT-style licences from NVIDIA. ShaderMake is a build tool only; MathLib's headers are
    built into NRD.
- **Used by.** `runtime/rt/rt_denoiser.cpp` and `runtime/rt/rt_scene.cpp`; see
  `docs/phase5-rt.md`, Denoising.

## NVIDIA Neural Radiance Cache (NRC) SDK: the path tracer's radiance cache

- **Source.** <https://github.com/NVIDIA-RTX/NRC>, tag `v0.16.0.0` (commit `7de30e4e`). The
  headers come from the repository. The DLLs and the import library are Git LFS objects,
  served by GitHub's media host; each one's pinned SHA-256 is its LFS object id.
  `tools/fetch_sdks.py` puts them in the git-ignored `runtime/thirdparty/nrc/`:
  - `Include/*.h`, `Include/*.hlsli`
  - `Bin/x64/NRC_D3D12.dll`, `cudart64_13.dll`, `nvrtc64_130_0.dll`, `nvrtc-builtins64_134.dll`
  - `Lib/x64/NRC_D3D12.lib`
  - `License.md`, `Readme.md`

  No sign-in, developer account or click-through is involved. Spencer approved the download.
- **No CUDA install.** The SDK ships the CUDA runtime and NVRTC DLLs it uses. The CUDA
  Toolkit is not needed to build or run it. It needs an NVIDIA GPU.
- **Build.** The D3D12 backend compiles `d3d12_radiance_cache.cpp` against the headers and
  links the import library. `NRC_D3D12.dll` is delay-loaded, so the game starts without it.
  At configure time, CMake turns the SDK's HLSL into a header in the build folder for the path
  tracer's shaders. The four DLLs are copied next to the executable. Nothing from the SDK is
  committed.
- **Licence.** The **NVIDIA RTX SDKs License** (`License.md`, the same as NRD's and the DLSS
  runtime's), with its RTX supplement. It is accepted by use. Clauses to keep in mind before
  any public release (my reading, not legal advice):
  - The SDK may ship only inside an application with "material additional functionality"
    (§1(c), §2(a)), never on its own (§4(b)).
  - It may not be made subject to an open-source licence (§4(e)). It is fetched, never
    committed.
  - The supplement asks for NVIDIA's attribution in the credits (§7.1(c)).
  - The CUDA runtime and NVRTC DLLs come with the SDK. I have not checked them against the
    CUDA Toolkit's own redistribution terms.
- **Used by.** `runtime/gpu/d3d12/d3d12_radiance_cache.cpp`, `runtime/rt/rt_nrc.cpp` and
  `runtime/rt/rt_scene.cpp`; see `docs/phase5-rt.md`, "Neural Radiance Cache".

## Launcher (Phase 7): Rust toolchain, Slint and the crates

* **Rust 1.100.1.** Was already installed on the dev PC with rustup, for this user only. It is
  pinned in `launcher/rust-toolchain.toml`. Rust is MIT OR Apache-2.0 and is a
  build tool only.
* **Slint 1.19.1** is offered under GPL-3.0-only, the Slint Royalty-free Desktop License 2.0,
  or a commercial licence. The launcher uses the **Royalty-free License 2.0**. Its
  attribution condition, §2(a), is met by the `AboutSlint` widget on the About screen (F1,
  the header's About button, or Y on a controller). Under that licence:
  * Slint may not be distributed on its own, outside the application.
  * The application may not expose Slint's APIs.
  * Licence notices in Slint's source may not be removed.
* **Crates.** All are pinned by `launcher/Cargo.lock`: 349 for Windows, build-time ones included. Licences, from
  `cargo metadata` (2026-12-24):

| Licence | Crates |
|---|---|
| MIT and/or Apache-2.0, in their various spellings (one also Unicode-3.0) | 223 |
| MIT | 42 |
| Unicode-3.0 (the ICU4X data crates) | 27 |
| Slint's three licences, used under Royalty-free 2.0 | 13 |
| Apache-2.0 | 12 |
| Zlib, or Zlib among options | 13 |
| BSD-3-Clause, or among options | 7 |
| BSL-1.0 | 2 |
| Unlicense, ISC, BSD-2-Clause, CC0 or 0BSD, alone or among options | 10 |

* Apart from Slint's own option, there is nothing copyleft. `bindgen` and `clang-sys` are
  build-time only.
* The full per-crate list with licence texts (THIRD-PARTY-LICENSES.txt) is written next to the shipped launcher by `launcher/tools/package.py`.

## NVIDIA Neural Texture Compression (LibNTC) and the CUDA redistributable

- **Source.** Everything is pinned in `tools/fetch_sdks.py` and unpacked into git-ignored
  folders. No sign-in, developer account or click-through is involved. Spencer approved the
  downloads, including the CUDA zips, which install nothing.

| Piece | Version (pin) | Where | Licence |
|---|---|---|---|
| NVIDIA RTXNTC-Library (LibNTC) | 0.10.1 (`a8dca629`, the commit RTXNTC v0.10.1-beta names) | `runtime/thirdparty/ntc/libntc` | NVIDIA RTX SDKs License (`LICENSE.txt`); RapidJSON (MIT) and others in `ThirdPartyLicenses.txt` |
| NVIDIA libdeflate (LibNTC's submodule) | `e1b0f799` | `.../libntc/external/libdeflate` | MIT (`COPYING`) |
| Microsoft DirectX-Headers | v1.722.0-preview | `runtime/thirdparty/ntc/directx-headers` | MIT (`LICENSE`) |
| NVIDIA ShaderMake | `5daebdb` | `runtime/thirdparty/ntc/shadermake` | MIT (`LICENSE.txt`) |
| CUDA 13.3.1 redistributable: cuda_nvcc 13.3.73, cuda_crt 13.3.73, cuda_cudart 13.3.29, libnvvm 13.3.73 | zips from developer.download.nvidia.com/compute/cuda/redist (SHA-256 from `redistrib_13.3.1.json`) | `runtime/thirdparty/cuda` | NVIDIA CUDA Toolkit EULA (`LICENSE.cuda_*`) |
| CUDA 13.3.1 redistributable: cccl 13.3.3.4.1 (libcu++, CUB, Thrust headers) | as above | `runtime/thirdparty/cuda` | Apache-2.0 with LLVM exception (`LICENSE.cccl`) |

- **Build.** `runtime/CMakeLists.txt` builds LibNTC as its own CMake project with MSVC, using
  the `vcvars64.bat` that `vswhere` finds, since nvcc needs MSVC as its host compiler. The
  result is `libntc.dll`:
  - The Vulkan part is on (Phase 5 milestone 24), with the pinned Vulkan-Headers 1.4.363 in
    place of the ones LibNTC would fetch. The Slang part is off: LibNTC is built from a copy of
    its sources in the build folder (`libntc-src`), with two checked edits that leave out the
    one Slang shader (the Vulkan CoopVec FP8 decoder, never asked for). The fetched tree is not
    changed.
  - Its shaders are compiled with the pinned DXC 1.10. ShaderMake downloads no compiler.
  - With the CUDA zips present, LibNTC can also compress. The `ntc_pack` tool is built only
    then.
  - Nothing from any of these is committed.
- **What ships.** `libntc.dll` goes next to the executable and is delay-loaded. It contains
  the CUDA runtime, statically linked (`cudart_static.lib`). The CUDA EULA's Attachment A
  lists that library as redistributable.
  - The compiler pieces (nvcc, NVVM, the headers) are build tools only and do not ship.
  - LibNTC falls under the same RTX SDKs License clauses as NRC above (my reading, not legal
    advice): it ships only inside the application, never on its own; no open-source
    licence; NVIDIA attribution in the credits.
- **Not used.** LibNTC's D3D12 Cooperative Vector (LinAlg) path is marked "testing only, DO NOT
  SHIP" in its README. It is turned off (`enableCooperativeVector = false`); the game uses
  the Int8 (DP4a) shader. The preview driver the README mentions needs an NVIDIA developer
  account and is not used.
- **Used by.** `runtime/gpu/d3d12/d3d12_ntc.cpp`, `runtime/gpu/material_overrides.cpp` and
  `runtime/tools/ntc_pack.cpp`; see `docs/phase5-rt.md`, "Neural Texture Compression".

## Vulkan: Vulkan-Headers, volk, Vulkan Memory Allocator (Phase 6)

- **Source.** Each comes from its GitHub repository's source archive at a pinned commit, checked
  against a pinned SHA-256 by `tools/fetch_sdks.py`, into the git-ignored
  `runtime/thirdparty/vulkan/`. No sign-in or licence click-through is involved. Spencer
  approved the download.

| Piece | Version (commit) | Licence |
|---|---|---|
| Khronos Vulkan-Headers | v1.4.363 (`6802bb47`) | Apache-2.0 OR MIT (`LICENSE.md`) |
| volk | 1.4.350 (`3ca312a4`) | MIT (`LICENSE.md`) |
| AMD Vulkan Memory Allocator | v3.5.0 (`0f1a757d`) | MIT (`LICENSE.txt`) |

- **Ships.** volk and VMA are compiled into the executable, so their MIT notices ship with
  binary builds. The headers are used at build time only. The Vulkan loader (`vulkan-1.dll`)
  is the GPU driver's own, loaded at run time. It is not shipped.
- **Used by.** `runtime/gpu/vulkan/` (docs/phase6-vulkan.md).

## Jolt Physics (Phase 8)

- **Source.** The GitHub source archive at the commit of tag v5.7.0, checked against a pinned
  SHA-256 by `tools/fetch_sdks.py`, into the git-ignored `runtime/thirdparty/jolt/`. No sign-in
  or click-through. Spencer approved the download.

| Piece | Version (commit) | SHA-256 of the archive | Licence |
|---|---|---|---|
| Jolt Physics | 5.7.0 (`cf16769b`) | f612cdaca369a5ba75bb08819486d2f62703f224a17e0c10d4846e4f4105a549 | MIT (`LICENSE`) |

- **Used by.** `native/engine/solid_world.cpp`, which moves the solid bodies of the native game code
  in place of the original's PhysX. So far only the tests of the native code link it. The game
  that players run does not, so its notice does not ship yet; it must once the game links it.

## Vulkan validation layer (Phase 6, development only)

- **Source.** Each comes from its GitHub source archive at the commit the layer's
  `scripts/known_good.json` pins, checked against a pinned SHA-256 by `tools/fetch_sdks.py`,
  into the git-ignored `runtime/thirdparty/vulkan-layers/`. No sign-in or click-through.
  Spencer approved building it from source (rather than the LunarG installer).

| Piece | Version (commit) | Licence |
|---|---|---|
| Khronos Vulkan-ValidationLayers | vulkan-sdk-1.4.363.1 (`317cff06`) | Apache-2.0 (`LICENSE.txt`) |
| Khronos Vulkan-Utility-Libraries | `d498a40c` | Apache-2.0 (`LICENSE.md`) |
| Khronos SPIRV-Headers | `49654312` | MIT-style Khronos licence (`LICENSE`) |
| Khronos SPIRV-Tools | `ef96ed76` | Apache-2.0 (`LICENSE`) |
| Microsoft mimalloc | v3.5.3 (`d4881d33`) | MIT (`LICENSE`) |

- **Build.** `tools/build_vulkan_layers.py` builds them with CMake, Ninja and MSVC into the
  git-ignored `build/vulkan-layers/`. Nothing is installed or registered on the system.
- **Used by.** `--gpu-validation` with `Backend = vulkan` only. The game points the loader at
  that folder for its own process (`VK_ADD_LAYER_PATH`). It is never shipped.

## Other submodules

SDL3 (`runtime/thirdparty/SDL`, zlib license), XenonRecomp and XenosRecomp (`tools/`, MIT,
forks on branch `downpour`) and their own third-party code keep the licenses in their
repositories.

## Packaging tools (not shipped as separate files)

| Tool | Version | SHA-256 | Licence | Use |
|---|---|---|---|---|
| appimagetool (`appimagetool-x86_64.AppImage`, GitHub release 1.9.1, not "continuous") | 1.9.1 | ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0 | MIT; the type2 runtime it embeds in the AppImage is MIT | Pinned in `tools/fetch_sdks.py` (Linux only, `tools/appimagetool/`). Makes `DownpourLauncher-x86_64.AppImage`, in the cloud Linux container |
