#!/usr/bin/env python3
"""Fetch the pinned third-party SDK files the port builds against (headers) and ships next to
the executable (signed DLLs), into git-ignored folders under runtime/thirdparty/.

Each SDK is pinned to one release (a commit of its official GitHub repository); every file is
downloaded from that commit, or taken from the release's archive on its GitHub release page,
and checked against the SHA-256 recorded here, so a changed or corrupted download is refused. Versions, URLs and licences: docs/third-party-licenses.md.

    py tools/fetch_sdks.py            # fetch what is missing or wrong
    py tools/fetch_sdks.py --check    # only report the state, download nothing
    py tools/fetch_sdks.py --cache D  # take archives already downloaded into D (checked too)
    py tools/fetch_sdks.py --git      # source trees by `git fetch` of their pinned commit
    py tools/fetch_sdks.py --self-test  # the git path against a local repository (no network)

Source trees (TREES: NVIDIA NRD and the two libraries its build uses; the Vulkan headers,
volk and VMA; the Vulkan validation layers and what they build with) are pinned to the
SHA-256 of their GitHub source archive and unpacked whole; a stamp file in the folder records
the archive's hash. Several archives may unpack into one folder (the CUDA redistributable
pieces make one toolkit folder): each then names its own stamp file ('stamp'), and its
top-level LICENSE is kept as LICENSE.<piece> ('license_as').

Where GitHub's archive downloads are blocked (some CI and cloud networks), a source tree pinned
to a commit (its archive URL names the commit) is taken with `git fetch --depth 1` of that commit
instead, when the download fails or with --git: the fetched commit must be the pinned one, and
`git archive` of it is unpacked as the GitHub archive would be. Its stamp then records
"git <commit>" (a git archive is not byte-identical to GitHub's zip, so the archive hash cannot
be checked). Trees pinned by a tag have no commit here and keep needing the archive.

The build works without them: CMake compiles an SDK's integration only when its files are
present (see runtime/CMakeLists.txt), and the game then offers only the upscalers it has.
"""

import argparse
import hashlib
import os
import re
import shutil
import subprocess
import sys
import tempfile
import urllib.request
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

SDKS = [
    {
        # AMD FSR SDK (FidelityFX SDK) v2.4.0: FSR upscaling, FSR frame generation (D3D12) and FSR
        # Ray Regeneration (the denoiser) through the FFX API loader; the Vulkan loader and upscaler for the Vulkan
        # backend (this release has no Vulkan denoiser). The listed files are MIT-licensed
        # (Kits/FidelityFX/docs/license.md, second section, which names each).
        'name': 'AMD FSR SDK v2.4.0',
        'base': 'https://raw.githubusercontent.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/'
                '7539ae8b6568ad29ed78a753404351daf3b5cca7/Kits/FidelityFX/',
        'dest': 'runtime/thirdparty/fidelityfx',
        'files': [
            ('api/include/ffx_api.h', '4d9dcf243ef5efbf03340a02f16b51a22053243a22e8a9a0b3ce91c26982b4bf'),
            ('api/include/ffx_api.hpp', 'af441486342abfeb189c5672f3216a28446b582ad314ec4e754b81e20bb8a840'),
            ('api/include/ffx_api_types.h', '53f07c113a9ba493f297656e4481b6539aed0afc9f3cc8da682aa477d270c46c'),
            ('api/include/ffx_api_loader.h', '18d1901dbbc881e8131b91c65ad44bb3b4a1de6c31435d5b75236f16727ba80e'),
            ('api/include/dx12/ffx_api_dx12.h', 'c9afbc3c4c673723e9e5369a666f0ff54560543b5a93537f8ff453bf1c3bf530'),
            ('api/include/dx12/ffx_api_dx12.hpp', 'a4f02dcf86ed5c05f76b3cb83d8b3410f0b8c96f5d6042e48cca30dd25bac7f2'),
            ('api/include/vk/ffx_api_vk.h', '09ac1855bc4c2f711243d6982909385072ca3f8d30db44d1a82ee5bd637832ad'),
            ('api/include/vk/ffx_api_vk.hpp', '7757c3ffa6b1e189bca5eec3b8c93aa8f802386642648a0dfeb8c2c52502e5ba'),
            ('upscalers/include/ffx_upscale.h', '13091e7fe5fd9c82b1fb7c044b9f08f664d9653f599d2ea500738709236fca4d'),
            ('upscalers/include/ffx_upscale.hpp', '52066379fd629080ed5c9a2821627cd7a3b972e6592565c7f3fa54a95404bac0'),
            ('denoisers/include/ffx_denoiser.h', '64deddd5482a302903b06d1a319b83e66d1792f493447204a2356de2d48f3ca5'),
            ('denoisers/include/ffx_denoiser.hpp', '875a1f7a79ce10a0b203a3da34a83b102158775e64b4bdabd129dc9d5a70bc21'),
            ('framegeneration/include/ffx_framegeneration.h', 'bc78a18aa95f5157b4699b0602700592b624788c5bc55d1762cb46a1b6557ca1'),
            ('framegeneration/include/ffx_framegeneration.hpp', '43854713e6e95f28a1dab783c20879f3c6cc465281ef8ad1c1a55d81c91a4a8d'),
            ('framegeneration/include/ffx_framegeneration_api_types.h', '396596af3df63310674e8036abd2ad0fcd061e61334e7a2c76653a2be3c686b4'),
            ('framegeneration/include/dx12/ffx_api_framegeneration_dx12.h', '8ddb1cb78f83caf3598509df4968e84c851504cd6c00d9923261a5fc2c7ef0ed'),
            ('framegeneration/include/dx12/ffx_api_framegeneration_dx12.hpp', 'c4a4e2d7a97e92216d66d698216dcff690babce58e92671296353f479e27139c'),
            ('signedbin/amd_fidelityfx_loader_dx12.dll', 'e2191d3c0828be45eb8affd4e3ec0378f2293adc345b772a7170edcf3b021ecb'),
            ('signedbin/amd_fidelityfx_upscaler_dx12.dll', 'aad4fccccb29084a655f9a4f9f613bd22c8c03fb4a0f8840148cc6543b4ccace'),
            ('signedbin/amd_fidelityfx_denoiser_dx12.dll', '4ca5182d5c8a855441e0c82673716e4776f9afcfadfdb4225d2fc6113b0f853c'),
            ('signedbin/amd_fidelityfx_framegeneration_dx12.dll', 'e6843252f58b0341a0d80f6a20bc0d840643ee95bc48c22cac08745344577bb6'),
            ('signedbin/amd_fidelityfx_loader_vk.dll', '38a56a01fb3565c0757d9f5c1e4e69de4b65e5f2e5769b323b200dc1f142bab9'),
            ('signedbin/amd_fidelityfx_upscaler_vk.dll', '4a7e895af6e0b615d40a84d59eb8c2b1054ad91cdd0c739567940270d51bdab7'),
            ('docs/license.md', '32357259b965d6a8001e9e508ba60eda6034027c5923a7d226ffbaff813c2bfb'),
        ],
    },
    {
        # Intel XeSS SDK v3.0.2: XeSS Super Resolution (D3D12, and Vulkan through the same
        # libxess.dll), XeSS Frame Generation (libxess_fg.dll, D3D12) and Xe Low Latency
        # (libxell.dll), which frame generation requires. Intel Simplified Software
        # License (binary redistribution, LICENSE.txt).
        'name': 'Intel XeSS SDK v3.0.2',
        'base': 'https://raw.githubusercontent.com/intel/xess/8fe81bdbbaf00b3c1b733fd0d830c333dc84e6f0/',
        'dest': 'runtime/thirdparty/xess',
        'files': [
            ('inc/xess/xess.h', '98dc435f5aed252d83a161fc1f86223f20c67eb863214fe3b5cb215a3f6e3319'),
            ('inc/xess/xess_d3d12.h', 'a582a60c3e39ee6fd6aa4871e23082cfb5ec510f98a19fc04acf7a7edb2f6b6c'),
            ('inc/xess/xess_vk.h', '859086df3c531ceccab628b287f69bd9a4528045bcbdd8c639589082dcbf8977'),
            ('inc/xess/xess_debug.h', '067d2ba4cc8380d83b36d4648412cd1f911f7990085b0a063ae5b4adb0cce358'),
            ('inc/xess/xess_d3d12_debug.h', 'a1c1c2a2f10fa3602fbefbbb89d567c3ce92eaacc13448587b8d9eff1f151f53'),
            ('bin/libxess.dll', '251659dd84a3e84de67c886a4186e01f3eca49b00641906fe38bb6b807e5d5b7'),
            ('inc/xess_fg/xefg_swapchain.h', '39f20fc1eef0b5d3fd41e25a2c5c04734d1a2cbdcf3f3da1c86cefef181ce976'),
            ('inc/xess_fg/xefg_swapchain_d3d12.h', '1aa9a1c31214aaefb2c4ca4fd3bce29a166c8384148466d69f679ea554cf2dbc'),
            ('inc/xess_fg/xefg_swapchain_debug.h', '3600f2698fc747810948deb6fe568f105a8f40c003c73b6940262ae311f33aeb'),
            ('inc/xell/xell.h', '0a65a677001edf473156e6ed1d6cf97150fa12ff9930811bbaf4613b080c11b2'),
            ('inc/xell/xell_d3d12.h', 'e3b07f2f3adc317416a6aaa2343ae9b56c7707a34bb0e56fbefea14463a76bce'),
            ('bin/libxess_fg.dll', 'ec5e0c65e075570c6ede72618bb666d0be0c2e10b2ea9762c0fe8cb8e375ab27'),
            ('bin/libxell.dll', 'd2030dcd694fda8f2ec7e044b13e6db8f0b56d4ba9113a5efad334e3f3ded8c7'),
            ('LICENSE.txt', '784be42c39a4a4d03cf85d88e15e59d75828fca773ce45b8dbfffbd7eaf208df'),
            ('third-party-programs.txt', 'e8d8899dbfc4de0e8ca25560be9358e03c1405d7c956d20a1838c3c709b9b51c'),
        ],
    },
    {
        # AMD Anti-Lag 2 SDK v2.0.0a (commit 390aa4a8): header-only, MIT (LICENSE.txt). The
        # implementation is in AMD's driver (amdxc64.dll); nothing is redistributed but the header.
        'name': 'AMD Anti-Lag 2 SDK v2.0.0a',
        'base': 'https://raw.githubusercontent.com/GPUOpen-LibrariesAndSDKs/AntiLag2-SDK/390aa4a8c8655d0ae6e90079db2c85e103a96da3/',
        'dest': 'runtime/thirdparty/antilag2',
        'files': [
            ('ffx_antilag2_dx12.h', '0554c804cfb02442974b90cf1887031bfd18d41fba2054a2cd23c8ee65e6265f'),
            ('LICENSE.txt', '020463d3b92d6d901c9b9d93a432359529be76883bb48f76eaeeecaea2f15c71'),
        ],
    },
    {
        # NVIDIA Streamline SDK v2.14.16 (commit 625db07d): DLSS Super Resolution, DLSS Ray
        # Reconstruction (sl.dlss_d, nvngx_dlssd.dll), DLSS Frame Generation (sl.dlss_g,
        # nvngx_dlssg.dll; RTX 40 and later) and Reflex. Streamline itself is MIT
        # (license.txt); nvngx_dlss.dll, nvngx_dlssd.dll and the DLSS / Reflex plugins are under
        # the NVIDIA RTX SDKs License (bin/x64/nvngx_dlss.license.txt, which names the DLSS SDK
        # and NGX SDK), accepted by use. The binaries exist only in the release archive, so the archive is fetched from
        # the GitHub release, checked, and only the listed members are kept.
        'name': 'NVIDIA Streamline SDK v2.14.16',
        'archive': 'https://github.com/NVIDIA-RTX/Streamline/releases/download/v2.14.16/streamline-sdk-v2.14.16.zip',
        'archive_sha256': '32041e51db0cab709a271b72a352281b690c2abbd669a827809401a5dd23956b',
        'dest': 'runtime/thirdparty/streamline',
        'files': [
            ('include/sl.h', 'e1e81a7428d15b30db37587e9469bd68a56d630d820a4accec0aee3b17e157dd'),
            ('include/sl_appidentity.h', '1337385ac9867d66fa6beb34c750e79aaf25a74a156a47e83f24937299dade87'),
            ('include/sl_consts.h', '17de74afda2cb96204ff380464bed926f660d92015fe0304dff4e329509c88b9'),
            ('include/sl_core_api.h', '328dc3a2c1dee579c200ca97e2d5b1ec38c893be4ba2745ef5ad506af7172e81'),
            ('include/sl_core_types.h', 'f420cb052ce14489fc9fa0d933c3ed81a010deb01fa13b1aa8d45da1c5ba3234'),
            ('include/sl_device_wrappers.h', 'af7741305b1a468c3a83efaa2005ecd53d2ffd7aadb8ec6868c9dcb4a8a8e3a1'),
            ('include/sl_dlss.h', 'd2c8c61fa71794c8ba424cebce5b3079ebfab8e47ed98b4b00cf8b257ecfd6b5'),
            ('include/sl_dlss_d.h', '6e51cf9815301c597d0657970a668147e34a20db5a76d0af254ec11248f5c4fe'),
            ('include/sl_dlss_g.h', '1fc18cbe004e280df1f787276d08a1b28b8a8c4c65856fbaa659f56dff6a915d'),
            ('include/sl_helpers.h', '48629edbf25dfdb6444c91235fc278f0f9a5878243fae83204c5906ce9eacd8a'),
            ('include/sl_helpers_vk.h', '82604567d239d00ac0ac2270cec744f6f11266e1d9d5187a95d4954f76d8c41c'),
            ('include/sl_hooks.h', 'cfeff70a52e1cc012cf4c955a15cc9d0b290f7e084dcb3c0168a9af06ff8f122'),
            ('include/sl_pcl.h', 'f43c5135fc8d5349ccd345e424f8cf1f61953a9f17e9897204b0741a3ab7b0fb'),
            ('include/sl_reflex.h', '3b623a1189e04a686384d224a58c4ad9974c4e6e3204077676f6ec529475164c'),
            ('include/sl_result.h', '2a0f6c12863bdc00b38910a5ec85d1f083c5671ee817a920afe626ac2a9100f7'),
            ('include/sl_security.h', 'a36b1c20394402bee7ce738089a5a1305ff6e9dd9dd517566154ce834f7c32b4'),
            ('include/sl_struct.h', '28deda67ea1a74371dd4f33ff4842b7db03b2db007001da6db06f6982297928d'),
            ('include/sl_version.h', '2a43f565b45a07d4a4259dc61038ec93a7fb8ce7cb3509ea1fbeeb217f9a1ce8'),
            ('bin/x64/sl.interposer.dll', 'b1d7395aebd7b9722841d64dcf7433680020b6a8e421f851c16d5ba0c2182edf'),
            ('bin/x64/sl.common.dll', '38eea3b4209afc455636ea372b5933d65fcc13becec6c84d101dcfc4d8648f75'),
            ('bin/x64/sl.dlss.dll', '18871eea87c90345da97d8109faa81ea7d5840e8d99b51b55b0e46cfa177f84e'),
            ('bin/x64/sl.reflex.dll', '443577e869352436ff7ec8f4d9c90418d3e95368436ce219261e0f4f07a38122'),
            ('bin/x64/sl.pcl.dll', '5698c38e722318681f215c9fe68e45b9bedd51378acc699d8eee26e961e57770'),
            ('bin/x64/nvngx_dlss.dll', 'd00b5b0ab29c3ca101b70c3a5ecb3a01b7ef33766a3383a28a18623083e6123e'),
            ('bin/x64/sl.dlss_d.dll', '8dff36fd063094eb1f659e8d4dcd52c7423859a9c4a3df3796084c48412d60ac'),
            ('bin/x64/nvngx_dlssd.dll', 'b49435ae346f227feafe7bbe937d88277ea0ee7323975ec06488f377fdb46cee'),
            ('bin/x64/sl.dlss_g.dll', '3ed9538df724993bea8a050195a6a78b9c8c8a566d5b05ade477aab3c390e90f'),
            ('bin/x64/nvngx_dlssg.dll', '8d59d49b36410dd6b62fef2503a5871d347415bd85d943fa0848563a95dd50c7'),
            ('bin/x64/nvngx_dlss.license.txt', '3027f23ca5a46dd9cb8183fbd522983a86f64d7daac5982912bf9f214671f294'),
            ('bin/x64/reflex.license.txt', 'ebf83c07fb3b2939908c3795d887afde3161c89a28ba391724efc784ce1bdabe'),
            ('license.txt', '7b6f23e7d6f3ad6292f9308d2b42cdc3d82ae4e9b2abb55f230279d83bedd43d'),
            ('3rd-party-licenses.md', 'cb251639994465f31d2178c16acedf1ff4f9cef1c370a09782ed36d4c86c1dca'),
        ],
    },
    {
        # Microsoft DirectStorage 1.4.0 (NuGet Microsoft.Direct3D.DirectStorage; the package is a
        # zip archive): async file reads straight into D3D12 resources, for /mods/ texture packs
        # (runtime/gpu/d3d12/d3d12_direct_storage.cpp). Microsoft Software License Terms
        # (LICENSE.txt; the package does not require licence acceptance): dstorage.dll and
        # dstoragecore.dll may be redistributed (distributable_files.txt). Headers MIT
        # (LICENSE-CODE.txt).
        'name': 'Microsoft DirectStorage 1.4.0',
        'archive': 'https://api.nuget.org/v3-flatcontainer/microsoft.direct3d.directstorage/1.4.0/'
                   'microsoft.direct3d.directstorage.1.4.0.nupkg',
        'archive_sha256': '0838e7f71b14acfbd1ac7ecc5e943f6c95e4f4e679e8a67f8ff6e7c102414321',
        'dest': 'runtime/thirdparty/directstorage',
        'files': [
            ('native/include/dstorage.h', '3f966750423b59145bd05b2ccd889b819f0484813baafbc1345cb16e544b4f87'),
            ('native/include/dstorageerr.h', '07ea8182503c25dd1684d3f9105db7b6fa70fc96dcdab18bd9de75fcec427fa2'),
            ('native/lib/x64/dstorage.lib', '1b7115378305cf9efe74dae22a821e1bb5be4e04fd7a642436eea32ab5279c3f'),
            ('native/bin/x64/dstorage.dll', '7f8d110fff4aaba15ba50135daf0584faa098942dc24f5853abfc66bd617e19d'),
            ('native/bin/x64/dstoragecore.dll', '7a5d3c9b5dee9ac9ac10af6761f5bb46b498f57c45b87bfa50aaf95210490cd8'),
            ('LICENSE.txt', 'bb689acff3c600d66216dab91dfcec34016cb0b7dffd7a19bd8b761df7932803'),
            ('LICENSE-CODE.txt', '903df5512f7d02609fed0c780a9b704f5a3eeb6e4d84ebe42a29845c81899a3c'),
            ('NOTICES.txt', 'f4fa68f4ac01bc7ec29c589fb819225f0c360f710ee53d6066c356f2b18cdd90'),
            ('distributable_files.txt', 'ecbae1d2e73ec2ff1ffc96a001329326ebada704495adedb6d79625bcf2c67b4'),
        ],
    },
    {
        # Microsoft DirectX 12 Agility SDK 1.621.0 (NuGet Microsoft.Direct3D.D3D12; the package
        # is a zip archive): the D3D12 runtime with Shader Model 6.10 (LinAlg) and the newer
        # feature queries, loaded from a D3D12 folder next to the executable when
        # graphics.ini AgilitySdk is on (runtime/gpu/d3d12/d3d12_agility.cpp). Microsoft
        # Software License Terms (LICENSE.txt; the package does not require licence
        # acceptance): D3D12Core.dll and d3d12SDKLayers.dll may be redistributed
        # ("distributable files.txt"). Headers MIT (LICENSE-CODE.txt); d3d12.h is kept for
        # reference only (the build uses the Windows SDK's headers).
        'name': 'Microsoft DirectX 12 Agility SDK 1.621.0',
        'archive': 'https://api.nuget.org/v3-flatcontainer/microsoft.direct3d.d3d12/1.621.0/'
                   'microsoft.direct3d.d3d12.1.621.0.nupkg',
        'archive_sha256': '560fb6b1904812529fb505a71840674ec1f34bbe48fba47729170370cdaf0141',
        'dest': 'runtime/thirdparty/agility',
        'files': [
            ('build/native/bin/x64/D3D12Core.dll', '156098a8827828f378fc62d1a148b44cd062429e7dec14f109540f7b5b2048df'),
            ('build/native/bin/x64/d3d12SDKLayers.dll', 'c88965578df1e99c12beb178c77aee0c0359c85f0f50e506cb08afe12ec10cdd'),
            ('build/native/include/d3d12.h', '639ca5f21e0f12e3ec8f38da7da33e3af24dbab288b7270aa72dfaf695544aca'),
            ('LICENSE.txt', 'c30b054818f141f016901bbb6260069bed3bdb0ee30bbad52f389258ec1a50af'),
            ('LICENSE-CODE.txt', '903df5512f7d02609fed0c780a9b704f5a3eeb6e4d84ebe42a29845c81899a3c'),
            ('distributable files.txt', '18be111795af241547e17596a010cb7606aa8670d9a26096425ba46a0f76ef9e'),
        ],
    },
    {
        # Microsoft DirectX Shader Compiler v1.10.2611 (GitHub release, November 2026): the
        # first release with Shader Model 6.10 (LinAlg). Used only at build time, by dxc.exe, for
        # the SM 6.10 shaders in runtime/rt/shaders/ (runtime/CMakeLists.txt); the game's own
        # shaders keep the compiler of the XenosRecomp submodule. Microsoft Software License
        # Terms for the binaries (LICENSE-MS.txt), MIT and LLVM licences for the source.
        'name': 'Microsoft DirectX Shader Compiler v1.10.2611',
        'archive': 'https://github.com/microsoft/DirectXShaderCompiler/releases/download/v1.10.2611/dxc_2026_11_26.zip',
        'archive_sha256': 'c3a3a2ae487b80907671eb2b141749a875fe316f50de228d1bf20eb96374f113',
        'dest': 'runtime/thirdparty/dxc-1.10',
        'files': [
            ('bin/x64/dxc.exe', 'b72f208e5df4d40c7eb52a241942f49f88dccc377af6701b4b575f80a8b1cc0c'),
            ('bin/x64/dxcompiler.dll', '518cca724267f5d89e1ab5610b70cdcb29311ed65bb9f20ce956f451e7245238'),
            ('bin/x64/dxil.dll', '5f85c590a2580c261c8969d1667b8ffeb9bd4bb4e983e067ec880ae4e7039b85'),
            ('LICENCE-MIT.txt', '903df5512f7d02609fed0c780a9b704f5a3eeb6e4d84ebe42a29845c81899a3c'),
            ('LICENSE-LLVM.txt', '729615317e28dd03907e46f0fc3b5e88f7853cee61d1a1471d2749335516b46f'),
            ('LICENSE-MS.txt', '734f72f239fe7b07b4c7203f294c1a7ce27095687278bab7e56d630d7c672963'),
        ],
    },
    {
        # NVIDIA Neural Radiance Cache (NRC) SDK v0.16.0.0 (tag v0.16.0.0): the D3D12 library,
        # its import library, the CUDA runtime and NVRTC DLLs it ships with (so no CUDA install
        # is needed), and the headers the path tracer includes (rt/rt_nrc.cpp; the C++ side
        # in gpu/d3d12/d3d12_radiance_cache.cpp). NVIDIA RTX SDKs License (License.md),
        # accepted by use. Headers from the repository; the binaries are Git LFS objects,
        # served by GitHub's media host (their SHA-256 is the LFS object id).
        'name': 'NVIDIA NRC v0.16.0.0 (headers)',
        'base': 'https://raw.githubusercontent.com/NVIDIA-RTX/NRC/7de30e4eb2a1a27118eb9a6acf5f715d757240c0/',
        'dest': 'runtime/thirdparty/nrc',
        'files': [
            ('Include/Nrc.hlsli', '2193c77a88ced30ab819f10049d1c071a7b461927d4f899fc9f792a8ac17b678'),
            ('Include/NrcCommon.h', '405434a0fa1011647c7d4e604648dd858a07864ea7ebf960fbd0bc44a8fc2144'),
            ('Include/NrcD3d12.h', 'f2eea5423f0d8978badfbc8e2d11b5acff8a1847b956108fe7100967d16f6a66'),
            ('Include/NrcHelpers.hlsli', '6b6801e8aa4501918834c3eacc78bb8bc01789d053f89dc87069f3a8288ccc32'),
            ('Include/NrcStructures.h', '3236335235d247f4e3fb58aabf55ffb987c789a0b2486586454ba979e6ee82cc'),
            ('License.md', '5575ad921bfe6027dc830887ff51ceb4097e31c2d538b6932cd4bbdf5c1899a9'),
            ('Readme.md', 'dd1f325e52374f5c838b974bffe4e33bfc33854a3bff9982c00255460906f145'),
        ],
    },
    {
        'name': 'NVIDIA NRC v0.16.0.0 (binaries)',
        'base': 'https://media.githubusercontent.com/media/NVIDIA-RTX/NRC/7de30e4eb2a1a27118eb9a6acf5f715d757240c0/',
        'dest': 'runtime/thirdparty/nrc',
        'files': [
            ('Bin/x64/NRC_D3D12.dll', '32aa1f36b361438b5dd3128213ec93fa676867286ef0710ae1746e794c819b93'),
            ('Bin/x64/cudart64_13.dll', 'd26fd1c2629594759af569a5252f94e4568d4ebeca67dc323834deb141aa278a'),
            ('Bin/x64/nvrtc64_130_0.dll', 'c92027e5eae58b6f272cafb438bf59b55deb02bd326b183956e84e0a180dbd14'),
            ('Bin/x64/nvrtc-builtins64_134.dll', '73768e90526e8a43d5eb356f0ffad198468e8c15e95d45a84c6c4b12fb9aa02f'),
            ('Lib/x64/NRC_D3D12.lib', '4c228e6fb85765129c8465fcc9e217e89bff4b51afa1062c8d57a78af499da34'),
        ],
    },
    {
        # appimagetool 1.9.1 (numbered release, never "continuous"): packs the Linux launcher into an
        # AppImage (launcher/packaging/linux/make-appimage.sh, APPIMAGETOOL=tools/appimagetool/...).
        # Linux only; only the type2 runtime it embeds ships inside the AppImage. MIT for both.
        'name': 'appimagetool 1.9.1',
        'base': 'https://github.com/AppImage/appimagetool/releases/download/1.9.1/',
        'dest': 'tools/appimagetool',
        'files': [
            ('appimagetool-x86_64.AppImage', 'ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0'),
        ],
        'linux_only': True,
        'executable': True,
    },
]


TREES = [
    {
        # NVIDIA NRD v4.18.0 (Real-time Denoisers): source, built by runtime/CMakeLists.txt.
        # NVIDIA RTX SDKs License (LICENSE.txt), accepted by use.
        'name': 'NVIDIA NRD v4.18.0',
        'archive': 'https://github.com/NVIDIA-RTX/NRD/archive/refs/tags/v4.18.0.zip',
        'archive_sha256': 'd9cb9476c11a8773bfe32d99d26e7038bac0ef3e09957f63e35c3b0fe9f29790',
        'prefix': 'NRD-4.18.0/',
        'dest': 'runtime/thirdparty/nrd',
    },
    {
        # ShaderMake at the commit NRD v4.18.0 names (its CMakeLists.txt): compiles NRD's
        # shaders at build time. MIT (LICENSE.txt).
        'name': 'NVIDIA ShaderMake 3f01623',
        'archive': 'https://github.com/NVIDIA-RTX/ShaderMake/archive/3f01623a76b092ac127d2debd79a672f55d77665.zip',
        'archive_sha256': 'becdd4593f09f42b191c3a9579569d6497869ad624fdb0275f7708508bfcadd7',
        'prefix': 'ShaderMake-3f01623a76b092ac127d2debd79a672f55d77665/',
        'dest': 'runtime/thirdparty/nrd-deps/shadermake',
    },
    {
        # MathLib v11, as NRD v4.18.0 names it. MIT (LICENSE.txt).
        'name': 'NVIDIA MathLib v11',
        'archive': 'https://github.com/NVIDIA-RTX/MathLib/archive/refs/tags/v11.zip',
        'archive_sha256': '33058c0f4452fd69dadad43e309acd276c9570a4c01dcb55a89c2ce54837cbab',
        'prefix': 'MathLib-11/',
        'dest': 'runtime/thirdparty/nrd-deps/mathlib',
    },
    {
        # Vulkan-Headers v1.4.363 (tag vulkan-sdk-1.4.363.0): the Vulkan backend's API headers
        # (Phase 6). Apache-2.0 OR MIT (LICENSE.md).
        'name': 'Khronos Vulkan-Headers v1.4.363',
        'archive': 'https://github.com/KhronosGroup/Vulkan-Headers/archive/6802bb4733b63ed5efd3adb308a6c885ef180ea1.zip',
        'archive_sha256': '3760505ffbd3589de77e1b9f5ba11eaac13d3c86869588e19f3df3e0fac7e69c',
        'prefix': 'Vulkan-Headers-6802bb4733b63ed5efd3adb308a6c885ef180ea1/',
        'dest': 'runtime/thirdparty/vulkan/headers',
    },
    {
        # volk 1.4.350: loads Vulkan's functions at run time (the game starts without Vulkan). MIT
        # (LICENSE.md).
        'name': 'volk 1.4.350',
        'archive': 'https://github.com/zeux/volk/archive/3ca312a4f38baa63d8006b6905abbeeb89c8087d.zip',
        'archive_sha256': '65a0b4070104a5f150801efcb7d1723ab55bfbf7a77d83963108cc43d288ec5d',
        'prefix': 'volk-3ca312a4f38baa63d8006b6905abbeeb89c8087d/',
        'dest': 'runtime/thirdparty/vulkan/volk',
    },
    {
        # Vulkan Memory Allocator v3.5.0: the Vulkan backend's GPU memory. MIT (LICENSE.txt).
        'name': 'AMD Vulkan Memory Allocator v3.5.0',
        'archive': 'https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator/archive/0f1a757da579831283413295cc7f3b47eb521c77.zip',
        'archive_sha256': '075be226837fbd9bbe6fb3f2d6d8ef8175d10c47f1eaf0b0694031834b4d8044',
        'prefix': 'VulkanMemoryAllocator-0f1a757da579831283413295cc7f3b47eb521c77/',
        'dest': 'runtime/thirdparty/vulkan/vma',
    },
    {
        # Vulkan-ValidationLayers vulkan-sdk-1.4.363.1: built from source by
        # tools/build_vulkan_layers.py for --gpu-validation on Vulkan. Apache-2.0 (LICENSE.txt). It
        # and the four below are at the commits its scripts/known_good.json pins.
        'name': 'Khronos Vulkan-ValidationLayers 1.4.363.1',
        'archive': 'https://github.com/KhronosGroup/Vulkan-ValidationLayers/archive/317cff060893783f96d4174f50491e6374eb3714.zip',
        'archive_sha256': '212cb938969586cd51f07984c32b42a9725f0765e00d8eaeb74dbc34a28ce04d',
        'prefix': 'Vulkan-ValidationLayers-317cff060893783f96d4174f50491e6374eb3714/',
        'dest': 'runtime/thirdparty/vulkan-layers/validation',
    },
    {
        # Vulkan-Utility-Libraries d498a40, for the validation layers. Apache-2.0 (LICENSE.md).
        'name': 'Khronos Vulkan-Utility-Libraries d498a40',
        'archive': 'https://github.com/KhronosGroup/Vulkan-Utility-Libraries/archive/d498a40c2e1fa6ce49667e8aaa4472c0db623cda.zip',
        'archive_sha256': '2a8bcb5dac0fef382885c390545b21eef5dab5c01ccd66fdc33a5d41b44a437a',
        'prefix': 'Vulkan-Utility-Libraries-d498a40c2e1fa6ce49667e8aaa4472c0db623cda/',
        'dest': 'runtime/thirdparty/vulkan-layers/utility',
    },
    {
        # SPIRV-Headers 4965431, for the validation layers. MIT-style Khronos licence (LICENSE).
        'name': 'Khronos SPIRV-Headers 4965431',
        'archive': 'https://github.com/KhronosGroup/SPIRV-Headers/archive/496543121ce6419f23d6fa5d7194ba66c36212d2.zip',
        'archive_sha256': 'b33782a6ccd124e6e02634f6382456b0aba2242c6ec5b68d07be20ee77a5b6bc',
        'prefix': 'SPIRV-Headers-496543121ce6419f23d6fa5d7194ba66c36212d2/',
        'dest': 'runtime/thirdparty/vulkan-layers/spirv-headers',
    },
    {
        # SPIRV-Tools ef96ed7, for the validation layers. Apache-2.0 (LICENSE).
        'name': 'Khronos SPIRV-Tools ef96ed7',
        'archive': 'https://github.com/KhronosGroup/SPIRV-Tools/archive/ef96ed763b43b59b33b31b362f09a02b729fa1c9.zip',
        'archive_sha256': '2a7666cfaec2818516019fccb8101a6e57c589417bef83a3c61d19ed63de1c1f',
        'prefix': 'SPIRV-Tools-ef96ed763b43b59b33b31b362f09a02b729fa1c9/',
        'dest': 'runtime/thirdparty/vulkan-layers/spirv-tools',
    },
    {
        # mimalloc v3.5.3, for the validation layers. MIT (LICENSE).
        'name': 'Microsoft mimalloc v3.5.3',
        'archive': 'https://github.com/microsoft/mimalloc/archive/d4881d338125e1cb7c47ba4cfb398d6f7c0c8d45.zip',
        'archive_sha256': '7437cfd11d69162ff5427dc6d06cb811f4c590ab35171b525a3a40f524c5c523',
        'prefix': 'mimalloc-d4881d338125e1cb7c47ba4cfb398d6f7c0c8d45/',
        'dest': 'runtime/thirdparty/vulkan-layers/mimalloc',
    },
    {
        # NVIDIA RTXNTC-Library (LibNTC) 0.10.1, the commit RTXNTC v0.10.1-beta pins:
        # Neural Texture Compression, built by runtime/CMakeLists.txt. NVIDIA RTX SDKs License
        # (LICENSE.txt), accepted by use.
        'name': 'NVIDIA LibNTC 0.10.1 (a8dca62)',
        'archive': 'https://github.com/NVIDIA-RTX/RTXNTC-Library/archive/a8dca629c51708273560c08e9df771a496e49011.zip',
        'archive_sha256': '8580d8ec296af2807c25280e87cd86c2014c447529f5718c04774f8f248dc3b8',
        'prefix': 'RTXNTC-Library-a8dca629c51708273560c08e9df771a496e49011/',
        'dest': 'runtime/thirdparty/ntc/libntc',
    },
    {
        # libdeflate at the commit LibNTC's submodule names (NVIDIA's fork, with GDeflate).
        # MIT (COPYING).
        'name': 'NVIDIA libdeflate e1b0f79 (LibNTC submodule)',
        'archive': 'https://github.com/NVIDIA/libdeflate/archive/e1b0f799d7da8bb9e022a91e3632ca194a8e41e6.zip',
        'archive_sha256': '6269c542972390e5541fab9478c5f8b6776dc7974fb4f4ccd132cd98b5f3d6f2',
        'prefix': 'libdeflate-e1b0f799d7da8bb9e022a91e3632ca194a8e41e6/',
        'dest': 'runtime/thirdparty/ntc/libntc/external/libdeflate',
    },
    {
        # DirectX-Headers v1.722.0-preview, as LibNTC's CMakeLists.txt names it. MIT (LICENSE).
        'name': 'Microsoft DirectX-Headers v1.722.0-preview (for LibNTC)',
        'archive': 'https://github.com/microsoft/DirectX-Headers/archive/refs/tags/v1.722.0-preview.zip',
        'archive_sha256': '9012a7b68a121f59c5575ac53bd12a779bb5db9ce8b95b1ca490a550d81cdc2f',
        'prefix': 'DirectX-Headers-1.722.0-preview/',
        'dest': 'runtime/thirdparty/ntc/directx-headers',
    },
    {
        # ShaderMake 5daebdb, as LibNTC's CMakeLists.txt names it: compiles LibNTC's shaders
        # with the pinned DXC 1.10 (no compiler download). MIT (LICENSE.txt).
        'name': 'NVIDIA ShaderMake 5daebdb (for LibNTC)',
        'archive': 'https://github.com/NVIDIA-RTX/ShaderMake/archive/5daebdbef45088fc2369d441391ecab0eba25e54.zip',
        'archive_sha256': 'd0257352174055397bb79d14069aebd1793af5c2882cc98cf7977a89ba4b26c1',
        'prefix': 'ShaderMake-5daebdbef45088fc2369d441391ecab0eba25e54/',
        'dest': 'runtime/thirdparty/ntc/shadermake',
    },
    {
        # CUDA 13.3.1 redistributable: cuda_nvcc 13.3.73, the compiler driver (nvcc, ptxas, fatbinary). No installer: the zip from
        # NVIDIA's redist folder (redistrib_13.3.1.json gives the SHA-256). Builds LibNTC's
        # compressor; nothing of it ships. CUDA Toolkit EULA (LICENSE).
        'name': 'NVIDIA CUDA 13.3.1 cuda_nvcc 13.3.73',
        'archive': 'https://developer.download.nvidia.com/compute/cuda/redist/cuda_nvcc/windows-x86_64/cuda_nvcc-windows-x86_64-13.3.73-archive.zip',
        'archive_sha256': '270214eaee58e49f8fca52a910a46afbfab227858e70897cba8afae10826280b',
        'prefix': 'cuda_nvcc-windows-x86_64-13.3.73-archive/',
        'dest': 'runtime/thirdparty/cuda',
        'stamp': '.fetched-cuda_nvcc',
        'license_as': 'cuda_nvcc',
    },
    {
        # CUDA 13.3.1 redistributable: cuda_crt 13.3.73, the device runtime headers nvcc includes. No installer: the zip from
        # NVIDIA's redist folder (redistrib_13.3.1.json gives the SHA-256). Builds LibNTC's
        # compressor; nothing of it ships. CUDA Toolkit EULA (LICENSE).
        'name': 'NVIDIA CUDA 13.3.1 cuda_crt 13.3.73',
        'archive': 'https://developer.download.nvidia.com/compute/cuda/redist/cuda_crt/windows-x86_64/cuda_crt-windows-x86_64-13.3.73-archive.zip',
        'archive_sha256': '9227ec7c80db10b7cb0d4ee71ed62ec7ae36e67890216413ab6f9afa35d577f0',
        'prefix': 'cuda_crt-windows-x86_64-13.3.73-archive/',
        'dest': 'runtime/thirdparty/cuda',
        'stamp': '.fetched-cuda_crt',
        'license_as': 'cuda_crt',
    },
    {
        # CUDA 13.3.1 redistributable: cuda_cudart 13.3.29, the CUDA runtime (LibNTC links it statically). No installer: the zip from
        # NVIDIA's redist folder (redistrib_13.3.1.json gives the SHA-256). Builds LibNTC's
        # compressor; nothing of it ships. CUDA Toolkit EULA (LICENSE).
        'name': 'NVIDIA CUDA 13.3.1 cuda_cudart 13.3.29',
        'archive': 'https://developer.download.nvidia.com/compute/cuda/redist/cuda_cudart/windows-x86_64/cuda_cudart-windows-x86_64-13.3.29-archive.zip',
        'archive_sha256': '1feb7dd266813ffe8dbc24e115183a5ac35a4795c8d34aca0df85ab616b64d9c',
        'prefix': 'cuda_cudart-windows-x86_64-13.3.29-archive/',
        'dest': 'runtime/thirdparty/cuda',
        'stamp': '.fetched-cuda_cudart',
        'license_as': 'cuda_cudart',
    },
    {
        # CUDA 13.3.1 redistributable: cccl 13.3.3.4.1, libcu++, CUB and Thrust headers. No installer: the zip from
        # NVIDIA's redist folder (redistrib_13.3.1.json gives the SHA-256). Builds LibNTC's
        # compressor; nothing of it ships. CCCL EULA (Apache-2.0 with LLVM exception) (LICENSE).
        'name': 'NVIDIA CUDA 13.3.1 cccl 13.3.3.4.1',
        'archive': 'https://developer.download.nvidia.com/compute/cuda/redist/cccl/windows-x86_64/cccl-windows-x86_64-13.3.3.4.1-archive.zip',
        'archive_sha256': '48fab83097a636c4119da28bd3c9c9af9327e34c1efed17a14449cc2956ca6d1',
        'prefix': 'cccl-windows-x86_64-13.3.3.4.1-archive/',
        'dest': 'runtime/thirdparty/cuda',
        'stamp': '.fetched-cccl',
        'license_as': 'cccl',
    },
    {
        # CUDA 13.3.1 redistributable: libnvvm 13.3.73, the NVVM compiler nvcc runs. No installer: the zip from
        # NVIDIA's redist folder (redistrib_13.3.1.json gives the SHA-256). Builds LibNTC's
        # compressor; nothing of it ships. CUDA Toolkit EULA (LICENSE).
        'name': 'NVIDIA CUDA 13.3.1 libnvvm 13.3.73',
        'archive': 'https://developer.download.nvidia.com/compute/cuda/redist/libnvvm/windows-x86_64/libnvvm-windows-x86_64-13.3.73-archive.zip',
        'archive_sha256': 'ca8f11d5173ac16a166be8fafefbf9676542a097de1fce61b3f17696dffc1f27',
        'prefix': 'libnvvm-windows-x86_64-13.3.73-archive/',
        'dest': 'runtime/thirdparty/cuda',
        'stamp': '.fetched-libnvvm',
        'license_as': 'libnvvm',
    },
    {
        # Jolt Physics 5.7.0 (tag v5.7.0). Solid bodies of the native game code. MIT (LICENSE).
        'name': 'Jolt Physics 5.7.0',
        'archive': 'https://github.com/jrouwe/JoltPhysics/archive/cf16769bb0ede9c45d57d06068ff0689e9702f5c.zip',
        'archive_sha256': 'f612cdaca369a5ba75bb08819486d2f62703f224a17e0c10d4846e4f4105a549',
        'prefix': 'JoltPhysics-cf16769bb0ede9c45d57d06068ff0689e9702f5c/',
        'dest': 'runtime/thirdparty/jolt',
    },
]
STAMP = '.fetched-sha256'


def sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for chunk in iter(lambda: f.read(1 << 20), b''):
            h.update(chunk)
    return h.hexdigest()


def download(url, path):
    with urllib.request.urlopen(url) as r, open(path, 'wb') as f:
        while chunk := r.read(1 << 20):
            f.write(chunk)


def install(tmp, path, rel, digest):
    """Moves a downloaded file into place if its SHA-256 is the pinned one; False if refused."""
    if sha256(tmp) != digest:
        os.remove(tmp)
        print('  REFUSED  ' + rel + ' (SHA-256 does not match the pinned release)')
        return False
    os.replace(tmp, path)
    print('  fetched  ' + rel)
    return True


def fetch_archive(url, digest, cache):
    """A temporary copy of the archive at url (from cache if it holds a good one), or None if the
    download's SHA-256 is not the pinned one. The caller removes it."""
    fd, archive = tempfile.mkstemp(suffix='.zip')
    os.close(fd)
    cached = os.path.join(cache, url.rsplit('/', 1)[1]) if cache else None
    if cached and os.path.isfile(cached) and sha256(cached) == digest:
        print('  from cache ' + cached)
        with open(cached, 'rb') as src, open(archive, 'wb') as dst:
            while chunk := src.read(1 << 20):
                dst.write(chunk)
    else:
        print('  downloading ' + url)
        download(url, archive)
    if sha256(archive) != digest:
        os.remove(archive)
        print('  REFUSED  the archive (SHA-256 does not match the pinned release)')
        return None
    return archive


def members(z):
    """An archive's file entries by their name with '/' separators. Some archives (DXC's) store
    names with '\\', which Python's zipfile turns into '/' only on Windows."""
    return {info.filename.replace('\\', '/'): info for info in z.infolist()}


def git_source(tree):
    """(repository URL, commit) a tree can be fetched from with git, or None: its 'git' entry
    {'repo', 'commit'} if it has one, else the commit its GitHub archive URL names."""
    if 'git' in tree:
        return tree['git']['repo'], tree['git']['commit']
    m = re.fullmatch(r'(https://github\.com/[^/]+/[^/]+)/archive/([0-9a-f]{40})\.zip', tree['archive'])
    return (m.group(1), m.group(2)) if m else None


def git_archive(repo, commit, prefix):
    """A temporary zip of `commit` of `repo` (members under `prefix`, as in GitHub's archive),
    from a shallow fetch of that commit only; None if git is missing or the fetch fails or
    returns another commit. The caller removes it."""
    git = shutil.which('git')
    if git is None:
        print('  no git on PATH for the fallback')
        return None
    work = tempfile.mkdtemp(prefix='fetch_sdks_git_')
    fd, archive = tempfile.mkstemp(suffix='.zip')
    os.close(fd)
    try:
        def run(*args):
            return subprocess.run([git, '-C', work, *args], capture_output=True, text=True)
        print('  git fetch %s %s' % (repo, commit))
        if run('init', '-q').returncode != 0 or run('fetch', '-q', '--depth', '1', repo, commit).returncode != 0:
            print('  REFUSED  git fetch failed')
            os.remove(archive)
            return None
        head = run('rev-parse', 'FETCH_HEAD').stdout.strip()
        if head != commit:
            print('  REFUSED  git fetched %s, not the pinned %s' % (head or 'nothing', commit))
            os.remove(archive)
            return None
        if run('archive', '--format=zip', '--prefix=' + prefix, '-o', archive, 'FETCH_HEAD').returncode != 0:
            print('  REFUSED  git archive failed')
            os.remove(archive)
            return None
        return archive
    finally:
        shutil.rmtree(work, ignore_errors=True)


def unpack(archive, tree, dest):
    """Unpacks the tree's members of `archive` into dest; False if a member would leave it."""
    with zipfile.ZipFile(archive) as z:
        for name, info in members(z).items():
            if not name.startswith(tree['prefix']) or info.is_dir():
                continue
            rel = name[len(tree['prefix']):]
            if rel == 'LICENSE' and 'license_as' in tree:
                rel = 'LICENSE.' + tree['license_as']
            path = os.path.normpath(os.path.join(dest, *rel.split('/')))
            if not path.startswith(os.path.normpath(dest) + os.sep):
                print('  REFUSED  ' + name + ' (outside the folder)')
                return False
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with z.open(info) as src, open(path, 'wb') as f:
                while chunk := src.read(1 << 20):
                    f.write(chunk)
    return True


def fetch_tree(tree, check, cache, use_git=False):
    """Unpacks a pinned source archive into its folder; the number of problems (0 or 1)."""
    dest = os.path.join(ROOT, *tree['dest'].split('/'))
    stamp = os.path.join(dest, tree.get('stamp', STAMP))
    source = git_source(tree)
    good = {tree['archive_sha256']} | ({'git ' + source[1]} if source else set())
    if os.path.isfile(stamp) and open(stamp).read().strip() in good:
        print('  ok       ' + tree['dest'])
        return 0
    if check:
        print('  missing  ' + tree['dest'])
        return 1
    archive, mark = None, tree['archive_sha256']
    if not use_git or source is None:
        try:
            archive = fetch_archive(tree['archive'], tree['archive_sha256'], cache)
        except Exception as e:  # blocked or offline: the git fallback below, if the tree has one
            print('  download failed (%s: %s)' % (type(e).__name__, e))
            if source is None:
                raise
    if archive is None and source is not None:
        archive, mark = git_archive(source[0], source[1], tree['prefix']), 'git ' + source[1]
    if archive is None:
        return 1
    try:
        if not unpack(archive, tree, dest):
            return 1
        with open(stamp, 'w') as f:
            f.write(mark + '\n')
        print('  unpacked ' + tree['dest'] + (' (git ' + source[1][:12] + ')' if mark != tree['archive_sha256'] else ''))
        return 0
    finally:
        os.remove(archive)


def self_test():
    """The git path against a local repository: a pinned commit unpacks with its stamp, another
    commit is refused. 0 on success."""
    if shutil.which('git') is None:
        print('self-test: no git on PATH (skipped)')
        return 77
    with tempfile.TemporaryDirectory() as d:
        repo, dest = os.path.join(d, 'repo'), os.path.join(d, 'out')
        def git(*args):
            subprocess.run(['git', '-C', repo, '-c', 'user.name=t', '-c', 'user.email=t@t', *args], check=True,
                           capture_output=True)
        os.makedirs(os.path.join(repo, 'include'))
        with open(os.path.join(repo, 'include', 'a.h'), 'w') as f:
            f.write('// a\n')
        with open(os.path.join(repo, 'LICENSE'), 'w') as f:
            f.write('MIT\n')
        git('init', '-q')
        git('add', '.')
        git('commit', '-q', '-m', 'one')
        commit = subprocess.run(['git', '-C', repo, 'rev-parse', 'HEAD'], capture_output=True, text=True).stdout.strip()
        git('config', 'uploadpack.allowAnySHA1InWant', 'true')
        tree = {'name': 'self-test', 'archive': 'https://example.invalid/none.zip', 'archive_sha256': '0' * 64,
                'prefix': 'tree-' + commit + '/', 'dest': '', 'license_as': 'piece',
                'git': {'repo': repo, 'commit': commit}}
        global ROOT
        saved, ROOT = ROOT, dest
        try:
            ok = fetch_tree(tree, False, None, use_git=True) == 0
            stamp = os.path.join(dest, STAMP)
            ok = ok and os.path.isfile(os.path.join(dest, 'include', 'a.h')) and os.path.isfile(os.path.join(dest, 'LICENSE.piece'))
            ok = ok and open(stamp).read().strip() == 'git ' + commit
            ok = ok and fetch_tree(tree, True, None) == 0  # the git stamp counts as in place
            bad = dict(tree, git={'repo': repo, 'commit': '1' * 40}, dest='')
            os.remove(stamp)
            ok = ok and fetch_tree(bad, False, None, use_git=True) == 1  # an unknown commit is refused
        finally:
            ROOT = saved
    print('self-test: ' + ('passed' if ok else 'FAILED'))
    return 0 if ok else 1


def fetch_sdk(sdk, check, cache):
    """Fetches an SDK's pinned files; the number of problems."""
    bad = 0
    archive = None  # the release archive, downloaded once when a member is needed
    try:
        for rel, digest in sdk['files']:
            path = os.path.join(ROOT, sdk['dest'], *rel.split('/'))
            if os.path.isfile(path) and sha256(path) == digest:
                print('  ok       ' + rel)
                continue
            if check:
                print('  missing  ' + rel)
                bad += 1
                continue
            os.makedirs(os.path.dirname(path), exist_ok=True)
            tmp = path + '.part'
            if 'archive' in sdk:
                if archive is None:
                    archive = fetch_archive(sdk['archive'], sdk['archive_sha256'], cache)
                    if archive is None:
                        return bad + 1
                with zipfile.ZipFile(archive) as z:
                    info = members(z).get(rel)
                    if info is None:
                        print('  MISSING  ' + rel + ' (not in the archive)')
                        bad += 1
                        continue
                    with z.open(info) as src, open(tmp, 'wb') as f:
                        while chunk := src.read(1 << 20):
                            f.write(chunk)
            else:
                download(sdk['base'] + rel, tmp)
            if not install(tmp, path, rel, digest):
                bad += 1
            elif sdk.get('executable'):
                os.chmod(path, 0o755)
    finally:
        if archive is not None and os.path.exists(archive):
            os.remove(archive)
    return bad


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--check', action='store_true', help='report only, download nothing')
    ap.add_argument('--cache', help='a folder of archives already downloaded (checked like downloads)')
    ap.add_argument('--git', action='store_true', help='source trees pinned to a commit: git fetch it, no archive')
    ap.add_argument('--self-test', action='store_true', help='check the git path on a local repository')
    args = ap.parse_args()
    if args.self_test:
        return self_test()
    failed = []  # names of the SDKs and trees with a problem
    skipped = []  # SDKs for another OS (CUDA's windows-x86_64 redist; appimagetool on Windows)
    for sdk in SDKS:
        print(sdk['name'])
        if os.name != 'nt' and 'windows-x86_64' in sdk.get('archive', ''):
            print('  skipped  (Windows only)')
            skipped.append(sdk['name'])
            continue
        if os.name == 'nt' and sdk.get('linux_only'):
            print('  skipped  (Linux only)')
            skipped.append(sdk['name'])
            continue
        try:
            if fetch_sdk(sdk, args.check, args.cache):
                failed.append(sdk['name'])
        except Exception as e:  # one SDK's failure (network, archive) does not stop the rest
            print('  FAILED   %s: %s' % (type(e).__name__, e))
            failed.append(sdk['name'])
    for tree in TREES:
        print(tree['name'])
        if os.name != 'nt' and 'windows-x86_64' in tree.get('archive', ''):
            print('  skipped  (Windows only)')
            skipped.append(tree['name'])
            continue
        try:
            if fetch_tree(tree, args.check, args.cache, args.git):
                failed.append(tree['name'])
        except Exception as e:
            print('  FAILED   %s: %s' % (type(e).__name__, e))
            failed.append(tree['name'])
    total = len(SDKS) + len(TREES) - len(skipped)
    print('\n%d of %d SDKs and source trees in place%s' % (total - len(failed), total,
          ' (%d for another OS skipped)' % len(skipped) if skipped else ''))
    for name in failed:
        print('  not in place: ' + name)
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
