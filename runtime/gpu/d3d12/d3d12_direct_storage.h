#pragma once
// Microsoft DirectStorage inside the D3D12 backend (d3d12_direct_storage.cpp): asynchronous file
// reads for /mods/ texture packs (Rhi::FileStreamer; docs/phase5-rt.md "DirectStorage").
// DirectStorage 1.4.0, pinned and fetched by tools/fetch_sdks.py into
// runtime/thirdparty/directstorage/ (docs/third-party-licenses.md); built only when CMake finds
// it (DOWNPOUR_HAS_DIRECTSTORAGE). dstorage.dll and dstoragecore.dll are copied next to the
// executable and loaded at run time, so the game still starts without them.

#include "rhi.h"

#include <memory>

namespace Rhi::D3D12
{
    // nullptr when this build has no SDK or dstorage.dll cannot be loaded (logged).
    std::unique_ptr<Rhi::FileStreamer> CreateDirectStorageStreamer();
}
