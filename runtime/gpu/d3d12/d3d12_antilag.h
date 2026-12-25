#pragma once
// AMD Anti-Lag 2 inside the D3D12 backend (d3d12_antilag.cpp). Anti-Lag 2 SDK v2.0.0a, a
// header-only MIT SDK pinned and fetched by tools/fetch_sdks.py into
// runtime/thirdparty/antilag2/ (docs/third-party-licenses.md); built only when CMake finds it
// (DOWNPOUR_HAS_ANTILAG2). The work is done by AMD's driver (amdxc64.dll, loaded by D3D12 on
// AMD GPUs); the SDK only reaches its interface.
//
// Like Reflex, it delays the start of a frame's simulation so that the CPU does not run ahead
// of the GPU: Update is called once per frame on the game thread, before input is read
// (Presenter::OnSwapIssued, through Rhi::Device::LatencySleep).

#include <cstdint>
#include <memory>

struct ID3D12Device;

namespace Rhi::D3D12
{
    class AntiLag
    {
    public:
        // On an AMD adapter (vendor 0x1002) whose driver has Anti-Lag 2: nullptr otherwise, or
        // when this build has no SDK (logged).
        static std::unique_ptr<AntiLag> Create(ID3D12Device* device, uint32_t vendor_id);
        ~AntiLag(); // releases the driver's interface; call before the device goes

        // Game thread only, like Reflex's calls.
        void SetEnabled(bool enabled);
        void Update(); // the per-frame delay (none while disabled)

    private:
        AntiLag();
        struct State;
        std::unique_ptr<State> m_state;
        bool m_enabled = false;
        [[maybe_unused]] uint32_t m_failures = 0; // used only with the SDK
    };
}
