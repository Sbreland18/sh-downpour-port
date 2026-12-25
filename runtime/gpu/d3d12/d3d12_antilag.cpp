// AMD Anti-Lag 2 (d3d12_antilag.h).

#include "d3d12_antilag.h"

#include "log.h"

#if defined(DOWNPOUR_HAS_ANTILAG2)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <d3d12.h>

#include <ffx_antilag2_dx12.h>

struct Rhi::D3D12::AntiLag::State
{
    AMD::AntiLag2DX12::Context context = {};
};

Rhi::D3D12::AntiLag::AntiLag() : m_state(std::make_unique<State>()) {}

Rhi::D3D12::AntiLag::~AntiLag()
{
    if (const ULONG references = AMD::AntiLag2DX12::DeInitialize(&m_state->context); references != 0)
        LOG_GPU(WARN, "Anti-Lag 2: the driver's interface still has %lu references at shutdown", references);
}

std::unique_ptr<Rhi::D3D12::AntiLag> Rhi::D3D12::AntiLag::Create(ID3D12Device* device, uint32_t vendor_id)
{
    constexpr uint32_t kAmd = 0x1002;
    if (vendor_id != kAmd)
        return nullptr; // VERIFIED_NOOP: Anti-Lag 2 is AMD's; other GPUs have their own (Reflex) or none.
    std::unique_ptr<AntiLag> anti_lag(new AntiLag());
    // S_OK only when the driver has Anti-Lag 2 (E_HANDLE: amdxc64.dll is not loaded).
    if (const HRESULT hr = AMD::AntiLag2DX12::Initialize(&anti_lag->m_state->context, device); hr != S_OK)
    {
        LOG_GPU(INFO, "Anti-Lag 2: not available in this AMD driver (0x%08lX)", static_cast<unsigned long>(hr));
        return nullptr;
    }
    LOG_GPU(INFO, "Anti-Lag 2: available (AMD driver)");
    return anti_lag;
}

void Rhi::D3D12::AntiLag::SetEnabled(bool enabled)
{
    if (enabled != m_enabled)
        LOG_GPU(INFO, "Anti-Lag 2: %s", enabled ? "on" : "off");
    m_enabled = enabled;
}

void Rhi::D3D12::AntiLag::Update()
{
    // The SDK sends the state to the driver only when it changes, then waits (if enabled).
    // No frame-rate limit of its own (0): the port's limiter stays in charge.
    if (const HRESULT hr = AMD::AntiLag2DX12::Update(&m_state->context, m_enabled, 0); FAILED(hr) && m_failures++ < 8)
        LOG_GPU(WARN, "Anti-Lag 2: Update failed (0x%08lX)", static_cast<unsigned long>(hr));
}

#else

struct Rhi::D3D12::AntiLag::State
{
};

Rhi::D3D12::AntiLag::AntiLag() = default;
Rhi::D3D12::AntiLag::~AntiLag() = default;

std::unique_ptr<Rhi::D3D12::AntiLag> Rhi::D3D12::AntiLag::Create(ID3D12Device* device, uint32_t vendor_id)
{
    (void)device;
    if (vendor_id == 0x1002)
        LOG_GPU(INFO, "Anti-Lag 2: this build has no Anti-Lag 2 SDK (run tools/fetch_sdks.py)");
    return nullptr;
}

void Rhi::D3D12::AntiLag::SetEnabled(bool enabled)
{
    m_enabled = enabled; // VERIFIED_NOOP: never constructed without the SDK (Create returns nullptr)
}

void Rhi::D3D12::AntiLag::Update() {} // VERIFIED_NOOP: never constructed without the SDK

#endif
