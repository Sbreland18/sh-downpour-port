// D3D12 backend of the RHI (rhi.h): device, direct queue, flip-model swap chain, frames in
// flight with their own command allocator and upload ring, a bindless root signature for the
// translated Xenos shaders, textures, samplers, pipelines, and PIX-compatible debug markers.

#include "d3d12_backend.h"
#include "d3d12_antilag.h"
#include "d3d12_direct_storage.h"
#include "d3d12_frame_generation.h"
#include "d3d12_streamline.h"
#include "d3d12_upscalers.h"
#include "dlss5_slot.h"
#include "port_config.h"
#include "log.h"
#include "present_shaders.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#define XXH_INLINE_ALL
#include <xxhash.h>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define NOGDI // wingdi.h defines ERROR, which collides with LogSeverity::ERROR
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <imgui.h>
#include <imgui_impl_dx12.h>

using Microsoft::WRL::ComPtr;

namespace
{
    constexpr uint32_t kBackBufferCount = 3;
    constexpr uint32_t kFramesInFlight = 3;
    // Presents queued ahead of the display (frame pacing, below: Wait for a present slot).
    constexpr uint32_t kMaxFrameLatency = 2;
    constexpr DXGI_FORMAT kBackBufferFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
    // Frame generation's UI colour and alpha: 16-bit alpha (Streamline asks for more than the
    // HDR10 back buffer's 2 bits), the colour encoded as the back buffer's.
    constexpr Rhi::Format kFrameGenUiFormat = Rhi::Format::R16G16B16A16_FLOAT;
    constexpr DXGI_FORMAT kFrameGenUiDxgiFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;
    constexpr uint64_t kUploadRingSize = 64ull << 20;   // per frame in flight, at first
    constexpr uint64_t kUploadRingMax = 512ull << 20;   // the most a frame slot's ring grows to
    constexpr uint32_t kDepthStencilViewCount = 64;
    constexpr uint32_t kShaderViewCount = 65536;        // bindless texture views
    constexpr uint32_t kOverlayViewCount = 16;          // the heap's last views: Dear ImGui's textures
    // Before them, per frame in flight: views made for each fixed-binding dispatch (DispatchFixed).
    constexpr uint32_t kFixedViewCount = 8192; // NRD: ReBLUR per tile, SIGMA per soft-shadowed light
    constexpr uint32_t kFixedViewBase = kShaderViewCount - kOverlayViewCount - kFixedViewCount * kFramesInFlight;
    constexpr uint32_t kBindlessViewLimit = kFixedViewBase; // views TextureIndex and outputs hand out
    constexpr uint32_t kSamplerCount = 256;
    constexpr uint32_t kRenderTargetViewCount = 256;    // back buffers + render target textures

    // Buffers read by shaders: compute dispatches and the scene's pixel shaders both.
    constexpr D3D12_RESOURCE_STATES kShaderResourceState =
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;

    // Root parameters (xenos_shader_common.h).
    enum RootParameter : UINT
    {
        kRootVertexConstants,   // b0 space4
        kRootPixelConstants,    // b1 space4
        kRootSharedConstants,   // b2 space4
        kRootTextures2D,        // t0 space0
        kRootTextures3D,        // t0 space1
        kRootTexturesCube,      // t0 space2
        kRootSamplers,          // s0 space3
        kRootPreviousConstants, // b3 space4 (Rhi::ConstantBlock::Previous)
        kRootRayScene,          // t0 space5 (Rhi::RasterRayBindings, ray-traced reflections)
        kRootRayBuffer0,        // t1 space5
        kRootRayBuffer1,        // t2 space5
        kRootRayConstants,      // b5 space4
        kRootParameterCount
    };

    // PIXBeginEvent / PIXEndEvent / PIXScopedEvent for D3D12 command lists without the
    // WinPixEventRuntime: ID3D12GraphicsCommandList::BeginEvent with metadata 0
    // (WINPIX_EVENT_UNICODE_VERSION in pix3.h) and a null-terminated UTF-16 string, the
    // legacy encoding that PIX, RenderDoc and Nsight decode.
    constexpr UINT kPixEventUnicodeVersion = 0;

    void PIXBeginEvent(ID3D12GraphicsCommandList* list, const char* name)
    {
        wchar_t wide[128];
        size_t i = 0;
        for (; name[i] != '\0' && i + 1 < std::size(wide); i++)
            wide[i] = wchar_t(static_cast<unsigned char>(name[i]));
        wide[i] = L'\0';
        list->BeginEvent(kPixEventUnicodeVersion, wide, UINT((i + 1) * sizeof(wchar_t)));
    }

    void PIXEndEvent(ID3D12GraphicsCommandList* list)
    {
        list->EndEvent();
    }

    class PIXScopedEvent
    {
    public:
        PIXScopedEvent(ID3D12GraphicsCommandList* list, const char* name) : m_list(list) { PIXBeginEvent(m_list, name); }
        ~PIXScopedEvent() { PIXEndEvent(m_list); }
        PIXScopedEvent(const PIXScopedEvent&) = delete;
        PIXScopedEvent& operator=(const PIXScopedEvent&) = delete;

    private:
        ID3D12GraphicsCommandList* m_list;
    };

    bool Check(HRESULT hr, const char* what)
    {
        if (SUCCEEDED(hr))
            return true;
        LOG_GPU(ERROR, "D3D12: %s failed (HRESULT 0x%08lX)", what, static_cast<unsigned long>(hr));
        return false;
    }

    std::string Narrow(const wchar_t* s)
    {
        std::string out;
        for (; *s != L'\0'; s++)
            out.push_back(*s < 0x80 ? char(*s) : '?');
        return out;
    }

    std::wstring Widen(const char* s)
    {
        std::wstring out;
        for (; *s != '\0'; s++)
            out.push_back(wchar_t(static_cast<unsigned char>(*s)));
        return out;
    }

    DXGI_FORMAT ToDxgi(Rhi::Format format)
    {
        switch (format)
        {
        case Rhi::Format::R8_UNORM: return DXGI_FORMAT_R8_UNORM;
        case Rhi::Format::R8G8_UNORM: return DXGI_FORMAT_R8G8_UNORM;
        case Rhi::Format::R8G8B8A8_UNORM: return DXGI_FORMAT_R8G8B8A8_UNORM;
        case Rhi::Format::R8G8B8A8_SNORM: return DXGI_FORMAT_R8G8B8A8_SNORM;
        case Rhi::Format::R8G8B8A8_UINT: return DXGI_FORMAT_R8G8B8A8_UINT;
        case Rhi::Format::R10G10B10A2_UNORM: return DXGI_FORMAT_R10G10B10A2_UNORM;
        case Rhi::Format::R16G16_FLOAT: return DXGI_FORMAT_R16G16_FLOAT;
        case Rhi::Format::R16G16B16A16_FLOAT: return DXGI_FORMAT_R16G16B16A16_FLOAT;
        case Rhi::Format::R32_FLOAT: return DXGI_FORMAT_R32_FLOAT;
        case Rhi::Format::R32G32_FLOAT: return DXGI_FORMAT_R32G32_FLOAT;
        case Rhi::Format::R32G32B32_FLOAT: return DXGI_FORMAT_R32G32B32_FLOAT;
        case Rhi::Format::R32G32B32A32_FLOAT: return DXGI_FORMAT_R32G32B32A32_FLOAT;
        case Rhi::Format::BC1_UNORM: return DXGI_FORMAT_BC1_UNORM;
        case Rhi::Format::BC2_UNORM: return DXGI_FORMAT_BC2_UNORM;
        case Rhi::Format::BC3_UNORM: return DXGI_FORMAT_BC3_UNORM;
        case Rhi::Format::BC5_UNORM: return DXGI_FORMAT_BC5_UNORM;
        case Rhi::Format::BC7_UNORM: return DXGI_FORMAT_BC7_UNORM;
        case Rhi::Format::D32_FLOAT_S8: return DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
        case Rhi::Format::R8_UINT: return DXGI_FORMAT_R8_UINT;
        case Rhi::Format::R16_FLOAT: return DXGI_FORMAT_R16_FLOAT;
        case Rhi::Format::R16_UNORM: return DXGI_FORMAT_R16_UNORM;
        case Rhi::Format::R16_UINT: return DXGI_FORMAT_R16_UINT;
        case Rhi::Format::R32_UINT: return DXGI_FORMAT_R32_UINT;
        case Rhi::Format::R16G16B16A16_UNORM: return DXGI_FORMAT_R16G16B16A16_UNORM;
        case Rhi::Format::R16G16B16A16_SNORM: return DXGI_FORMAT_R16G16B16A16_SNORM;
        case Rhi::Format::Unknown: break;
        }
        return DXGI_FORMAT_UNKNOWN;
    }

    D3D12_BLEND ToD3D(Rhi::BlendFactor f)
    {
        switch (f)
        {
        case Rhi::BlendFactor::Zero: return D3D12_BLEND_ZERO;
        case Rhi::BlendFactor::One: return D3D12_BLEND_ONE;
        case Rhi::BlendFactor::SrcColor: return D3D12_BLEND_SRC_COLOR;
        case Rhi::BlendFactor::InvSrcColor: return D3D12_BLEND_INV_SRC_COLOR;
        case Rhi::BlendFactor::SrcAlpha: return D3D12_BLEND_SRC_ALPHA;
        case Rhi::BlendFactor::InvSrcAlpha: return D3D12_BLEND_INV_SRC_ALPHA;
        case Rhi::BlendFactor::DestColor: return D3D12_BLEND_DEST_COLOR;
        case Rhi::BlendFactor::InvDestColor: return D3D12_BLEND_INV_DEST_COLOR;
        case Rhi::BlendFactor::DestAlpha: return D3D12_BLEND_DEST_ALPHA;
        case Rhi::BlendFactor::InvDestAlpha: return D3D12_BLEND_INV_DEST_ALPHA;
        case Rhi::BlendFactor::Constant: return D3D12_BLEND_BLEND_FACTOR;
        case Rhi::BlendFactor::InvConstant: return D3D12_BLEND_INV_BLEND_FACTOR;
        case Rhi::BlendFactor::SrcAlphaSaturate: return D3D12_BLEND_SRC_ALPHA_SAT;
        }
        return D3D12_BLEND_ONE;
    }

    // Alpha-channel blend factor: D3D12 rejects the *_COLOR factors there (E_INVALIDARG), but
    // for the alpha channel they mean the same as the *_ALPHA ones (as in Xenia's
    // kBlendFactorAlphaMap).
    D3D12_BLEND ToD3DAlpha(Rhi::BlendFactor f)
    {
        switch (f)
        {
        case Rhi::BlendFactor::SrcColor: return D3D12_BLEND_SRC_ALPHA;
        case Rhi::BlendFactor::InvSrcColor: return D3D12_BLEND_INV_SRC_ALPHA;
        case Rhi::BlendFactor::DestColor: return D3D12_BLEND_DEST_ALPHA;
        case Rhi::BlendFactor::InvDestColor: return D3D12_BLEND_INV_DEST_ALPHA;
        case Rhi::BlendFactor::Constant: return D3D12_BLEND_ALPHA_FACTOR;
        case Rhi::BlendFactor::InvConstant: return D3D12_BLEND_INV_ALPHA_FACTOR;
        default: return ToD3D(f);
        }
    }

    D3D12_BLEND_OP ToD3D(Rhi::BlendOp op)
    {
        switch (op)
        {
        case Rhi::BlendOp::Add: return D3D12_BLEND_OP_ADD;
        case Rhi::BlendOp::Subtract: return D3D12_BLEND_OP_SUBTRACT;
        case Rhi::BlendOp::RevSubtract: return D3D12_BLEND_OP_REV_SUBTRACT;
        case Rhi::BlendOp::Min: return D3D12_BLEND_OP_MIN;
        case Rhi::BlendOp::Max: return D3D12_BLEND_OP_MAX;
        }
        return D3D12_BLEND_OP_ADD;
    }

    D3D12_TEXTURE_ADDRESS_MODE ToD3D(Rhi::AddressMode m)
    {
        switch (m)
        {
        case Rhi::AddressMode::Wrap: return D3D12_TEXTURE_ADDRESS_MODE_WRAP;
        case Rhi::AddressMode::Mirror: return D3D12_TEXTURE_ADDRESS_MODE_MIRROR;
        case Rhi::AddressMode::Clamp: return D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        case Rhi::AddressMode::Border: return D3D12_TEXTURE_ADDRESS_MODE_BORDER;
        }
        return D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    }

    // Shader4ComponentMapping from an RHI swizzle (4 = 0, 5 = 1).
    UINT ToComponentMapping(const Rhi::Swizzle& s)
    {
        auto map = [](uint8_t c) -> UINT {
            if (c <= 3)
                return c;
            return c == 4 ? D3D12_SHADER_COMPONENT_MAPPING_FORCE_VALUE_0 : D3D12_SHADER_COMPONENT_MAPPING_FORCE_VALUE_1;
        };
        return D3D12_ENCODE_SHADER_4_COMPONENT_MAPPING(map(s.c[0]), map(s.c[1]), map(s.c[2]), map(s.c[3]));
    }

    using namespace Rhi::PresentShaders; // the present pass's HLSL, shared with the Vulkan backend

    class D3D12Device;

    class D3D12Texture final : public Rhi::Texture
    {
    public:
        ~D3D12Texture() override; // hands the resource and its views to the device (ReleaseTexture)
        uint32_t Width() const override { return width; }
        uint32_t Height() const override { return height; }
        Rhi::Format GetFormat() const override { return format; }

        ComPtr<ID3D12Resource> resource;
        D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
        uint32_t width = 0, height = 0;
        Rhi::Format format = Rhi::Format::Unknown;
        Rhi::TextureKind kind = Rhi::TextureKind::Texture2D;
        int32_t rtv = -1;
        int32_t dsv = -1;

        int32_t uav = -1;                                     // compute output view (heap slot), made on first use
        std::vector<std::pair<Rhi::Swizzle, uint32_t>> views; // bindless SRV indices
        std::weak_ptr<D3D12Device*> owner;                     // expires with the device
    };

    class D3D12Buffer final : public Rhi::Buffer
    {
    public:
        ~D3D12Buffer() override; // hands the resource to the device (RetireResource)
        uint32_t Size() const override { return size; }
        std::weak_ptr<D3D12Device*> owner; // expires with the device

        ComPtr<ID3D12Resource> resource;
        D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
        uint32_t size = 0;
        bool stream_output = false; // CreateStreamOutputBuffer: the filled-size counter is at offset size
        int32_t pool_class = -1;    // CreatePooledBuffer: the free list the resource goes back to
    };

    class D3D12Pipeline final : public Rhi::Pipeline
    {
    public:
        ~D3D12Pipeline() override; // hands the pipeline to the device (RetirePipeline)
        std::weak_ptr<D3D12Device*> owner; // expires with the device
        ComPtr<ID3D12PipelineState> state;
        D3D12_PRIMITIVE_TOPOLOGY topology = D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
        bool stream_output = false;
    };

    // Ray tracing (rhi.h): an acceleration structure's buffer and its build scratch, grown as
    // needed (the old ones are kept until the GPU is done with them).
    class D3D12AccelerationStructure final : public Rhi::AccelerationStructure
    {
    public:
        ~D3D12AccelerationStructure() override; // hands the buffers to the device (RetireResource)
        std::weak_ptr<D3D12Device*> owner;      // expires with the device
        ComPtr<ID3D12Resource> buffer, scratch;
        uint64_t buffer_size = 0, scratch_size = 0;
        std::wstring name;
    };

    class D3D12ComputePipeline final : public Rhi::ComputePipeline
    {
    public:
        ~D3D12ComputePipeline() override; // as above
        std::weak_ptr<D3D12Device*> owner;
        ComPtr<ID3D12PipelineState> state;
        ComPtr<ID3D12RootSignature> root; // fixed bindings (CreateFixedComputePipeline) only
        uint32_t textures = 0, storage_textures = 0;
        std::string name; // for the debug-marker check (CheckMarked)
    };

    // Compute root parameters (Rhi::ComputeBindings).
    enum ComputeRootParameter : UINT
    {
        kComputeConstants, // b0
        kComputeScene,     // t0 (root SRV: the TLAS)
        kComputeBuffer0,   // t1 (root SRV: raw buffer)
        kComputeBuffer1,   // t2
        kComputeOutput,    // u0 (table, one UAV)
        kComputeTextures,  // t0 space10 (table, bindless)
        kComputeSamplers,  // s0 space11 (table, bindless)
        kComputeOutput1,   // u1-u5 (tables, one UAV each)
        kComputeOutput2,
        kComputeOutput3,
        kComputeOutput4,
        kComputeOutput5,
        kComputeOutputBuffer, // u6 (root UAV: raw buffer)
        kComputeCacheBuffer0, // u7-u12 (root UAVs: a radiance cache's structured buffers)
        kComputeRootParameterCount = kComputeCacheBuffer0 + 6
    };

    class D3D12Device final : public Rhi::Device
    {
    public:
        ~D3D12Device() override
        {
            m_self.reset(); // textures destroyed from here on release nothing
            m_prebuild_stop = true;
            if (m_prebuild.joinable())
                m_prebuild.join();
            if (m_ntc_prepare.joinable())
                m_ntc_prepare.join();
            WaitIdle();
            if (m_overlay_ready)
                ImGui_ImplDX12_Shutdown();
            SavePipelineLibrary();
            if (m_fence_event != nullptr)
                CloseHandle(m_fence_event);
            if (m_framegen != nullptr)
                ReleaseSwapChain(); // the SDK's swap chain, then the SDK
            if (HANDLE slot = m_present_slot.load(); slot != nullptr)
                CloseHandle(slot);
            for (HANDLE old : m_old_present_slots)
                CloseHandle(old);
            m_antilag.reset(); // its interface before the device
            if (m_streamline != nullptr)
            {
                // Streamline's proxies go before slShutdown, the native objects after it.
                for (auto& b : m_back_buffers)
                    b.Reset();
                m_swap_chain.Reset();
                m_factory.Reset();
                m_adapter3.Reset();
                m_sl_device.Reset();
                m_streamline.reset();
            }
        }

        bool Init(const Rhi::NativeWindow& window, uint32_t width, uint32_t height, bool debug_layer, bool gpu_based_validation,
                  bool streamline)
        {
            m_hwnd = static_cast<HWND>(window.hwnd);
            UINT factory_flags = 0;
            if (debug_layer)
            {
                ComPtr<ID3D12Debug> debug;
                if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))))
                {
                    debug->EnableDebugLayer();
                    factory_flags |= DXGI_CREATE_FACTORY_DEBUG;
                    ComPtr<ID3D12Debug1> debug1;
                    if (gpu_based_validation && SUCCEEDED(debug.As(&debug1)))
                        debug1->SetEnableGPUBasedValidation(TRUE);
                    LOG_GPU(INFO, "D3D12 debug layer enabled%s", debug1 != nullptr ? ", with GPU-based validation" : "");
                }
                else
                    LOG_GPU(WARN, "D3D12 debug layer requested but not available (Graphics Tools not installed?)");
            }
            if (!Check(CreateDXGIFactory2(factory_flags, IID_PPV_ARGS(&m_factory)), "CreateDXGIFactory2"))
                return false;

            // First hardware adapter, by GPU preference, that supports feature level 12.0.
            DXGI_ADAPTER_DESC1 adapter_desc{};
            for (UINT i = 0;; i++)
            {
                ComPtr<IDXGIAdapter1> adapter;
                if (m_factory->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&adapter)) ==
                    DXGI_ERROR_NOT_FOUND)
                    break;
                DXGI_ADAPTER_DESC1 desc{};
                adapter->GetDesc1(&desc);
                if ((desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0)
                    continue;
                if (SUCCEEDED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&m_device))))
                {
                    m_adapter_name = Narrow(desc.Description);
                    m_vendor_id = desc.VendorId;
                    m_caps.vram_mb = uint32_t(desc.DedicatedVideoMemory >> 20);
                    adapter_desc = desc;
                    break;
                }
            }
            if (m_device == nullptr)
            {
                LOG_GPU(ERROR, "D3D12: no hardware adapter with feature level 12.0");
                return false;
            }
            if (debug_layer && SUCCEEDED(m_device.As(&m_info_queue))) // messages, logged by DrainDebugMessages
            {
                // Not stored: state-creation and object-lifetime information.
                D3D12_MESSAGE_SEVERITY hide[] = {D3D12_MESSAGE_SEVERITY_INFO, D3D12_MESSAGE_SEVERITY_MESSAGE};
                D3D12_INFO_QUEUE_FILTER filter{};
                filter.DenyList.NumSeverities = UINT(std::size(hide));
                filter.DenyList.pSeverityList = hide;
                m_info_queue->PushStorageFilter(&filter);
            }

            // NVIDIA Streamline (DLSS; d3d12_streamline.h), manual hooking: the queue comes from
            // its proxy of the device and the swap chain from its proxy of the factory.
            // The DLSS 5 slot (dlss5_slot.h): its folder goes to Streamline when the setting,
            // the files and the GPU allow; DLSS itself is checked once Streamline is up.
            {
                wchar_t exe[MAX_PATH] = {};
                GetModuleFileNameW(nullptr, exe, MAX_PATH);
                m_dlss5 = Dlss5Slot::Scan(std::filesystem::path(exe).parent_path());
                Rhi::RenderCaps gpu;
                gpu.adapter = m_adapter_name;
                gpu.vendor = m_vendor_id == 0x10DE ? Rhi::GpuVendor::Nvidia : Rhi::GpuVendor::Other;
                const std::string closed = Dlss5Slot::Gate(Port::Config::Get().dlss5, m_dlss5, gpu, false);
                LOG_GPU(INFO, "DLSS 5 slot: %s%s%s", Dlss5Slot::Describe(m_dlss5, Port::Config::Get().dlss5).c_str(),
                        closed.empty() ? "; folder given to Streamline" : "; closed: ", closed.c_str());
                for (const Dlss5Slot::File& f : m_dlss5.files)
                    LOG_GPU(INFO, "DLSS 5 slot:   %s (%llu bytes)", f.name.c_str(), static_cast<unsigned long long>(f.size));
                if (closed.empty() && streamline)
                    m_dlss5_folder = m_dlss5.folder.wstring();
            }
            if (streamline)
                m_streamline = Rhi::D3D12::Streamline::Create(m_device.Get(), adapter_desc.VendorId, adapter_desc.AdapterLuid, m_dlss5_folder);
            else
                LOG_GPU(INFO, "Streamline: off (--no-streamline)");
            if (m_streamline != nullptr)
            {
                ID3D12Device* device = m_device.Get();
                device->AddRef();
                if (m_streamline->Upgrade(reinterpret_cast<void**>(&device)))
                    m_sl_device.Attach(device);
                else
                    device->Release();
                IDXGIFactory6* factory = m_factory.Detach();
                m_streamline->Upgrade(reinterpret_cast<void**>(&factory)); // unchanged on failure
                m_factory.Attach(factory);
            }
            // AMD Anti-Lag 2 (d3d12_antilag.h), on AMD GPUs.
            m_antilag = Rhi::D3D12::AntiLag::Create(m_device.Get(), adapter_desc.VendorId);

            D3D12_COMMAND_QUEUE_DESC queue_desc{};
            queue_desc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
            ID3D12Device* queue_device = m_sl_device != nullptr ? m_sl_device.Get() : m_device.Get();
            if (!Check(queue_device->CreateCommandQueue(&queue_desc, IID_PPV_ARGS(&m_queue)), "CreateCommandQueue"))
                return false;
            m_queue->SetName(L"" DOWNPOUR_GAME_TITLE " direct queue");
            CreateFrameTimer(); // optional: GpuFrameMs then reports 0

            ChooseOutputFormat();
            // Tearing presents (sync interval 0 with VSync off: VRR displays, uncapped rates).
            ComPtr<IDXGIFactory5> factory5;
            BOOL tearing = FALSE;
            if (SUCCEEDED(m_factory.As(&factory5)) &&
                SUCCEEDED(factory5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tearing, sizeof(tearing))))
                m_tearing = tearing != FALSE;
            LOG_GPU(INFO, "D3D12: tearing presents %s", m_tearing ? "supported" : "not supported");
            if (!MakeSwapChain(width, height))
                return false;
            if (m_hdr && !m_hdr_space_set)
            {
                // The display reported HDR but the swap chain refused the colour space: SDR.
                m_hdr = false;
                m_back_format = kBackBufferFormat;
                if (!Check(m_swap_chain->ResizeBuffers(kBackBufferCount, width, height, m_back_format, SwapChainFlags()),
                           "ResizeBuffers (SDR fallback)"))
                    return false;
            }

            if (!CreateHeaps())
                return false;
            m_rtv_next = kBackBufferCount; // RTVs 0..2: back buffers

            for (auto& f : m_frames)
            {
                if (!Check(m_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&f.allocator)),
                           "CreateCommandAllocator") ||
                    !CreateUploadRing(f))
                    return false;
            }
            if (!Check(m_device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, m_frames[0].allocator.Get(), nullptr,
                                                   IID_PPV_ARGS(&m_list)),
                       "CreateCommandList"))
                return false;
            m_list->Close();
            if (!Check(m_device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_fence)), "CreateFence"))
                return false;
            m_fence_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
            if (m_fence_event == nullptr || !CreateBackBufferViews() || !CreateRootSignature() || !CreateDefaults() ||
                !CreateBlitPipeline())
                return false;
            InitRayTracing();
            QueryCapabilities();
            m_width = width;
            m_height = height;
            ProbeFrameGeneration();
            LOG_GPU(INFO, "D3D12 device on \"%s\": %ux%u, %u back buffers", m_adapter_name.c_str(), width, height,
                    kBackBufferCount);
            return true;
        }


        // The swap chain for the window at width x height: the frame generation SDK's when one
        // is set (m_framegen; Streamline's proxy for DLSS, made through its factory proxy like
        // the plain one), else DXGI's. Its frame-latency waitable object paces the game thread
        // (LatencySleep); a handle replaced here is closed with the device, as the game thread
        // may be waiting on it.
        bool MakeSwapChain(uint32_t width, uint32_t height)
        {
            DXGI_SWAP_CHAIN_DESC1 sc{};
            sc.Width = width;
            sc.Height = height;
            sc.Format = m_back_format;
            sc.SampleDesc.Count = 1;
            sc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            sc.BufferCount = kBackBufferCount;
            sc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
            sc.Flags = SwapChainFlags();
            ComPtr<IDXGISwapChain1> swap_chain;
            if (m_framegen != nullptr && m_framegen->OwnsSwapChain())
            {
                // The SDK makes the window's swap chain from a native factory (not Streamline's
                // proxy: the SDK's swap chain presents itself).
                ComPtr<IDXGIFactory2> native;
                if (!Check(CreateDXGIFactory2(0, IID_PPV_ARGS(&native)), "CreateDXGIFactory2 (frame generation)"))
                    return false;
                // And the native queue: with Streamline loaded m_queue is its proxy, which DXGI
                // cannot present from.
                ComPtr<ID3D12CommandQueue> queue = m_queue;
                if (m_streamline != nullptr)
                    if (void* base = m_streamline->Native(m_queue.Get()); base != nullptr)
                        queue.Attach(static_cast<ID3D12CommandQueue*>(base));
                Rhi::D3D12::FrameGenSwapChainDesc desc;
                desc.hwnd = reinterpret_cast<HWND__*>(m_hwnd);
                desc.desc = &sc;
                desc.factory = native.Get();
                desc.queue = queue.Get();
                IDXGISwapChain4* sdk_chain = nullptr;
                if (!m_framegen->CreateSwapChain(desc, &sdk_chain) || sdk_chain == nullptr)
                    return false;
                swap_chain.Attach(sdk_chain);
            }
            else if (!Check(m_factory->CreateSwapChainForHwnd(m_queue.Get(), m_hwnd, &sc, nullptr, nullptr, &swap_chain),
                            "CreateSwapChainForHwnd"))
                return false;
            if (!Check(swap_chain.As(&m_swap_chain), "IDXGISwapChain3"))
                return false;
            if (FAILED(m_swap_chain->SetMaximumFrameLatency(kMaxFrameLatency)))
                LOG_GPU(WARN, "D3D12: the swap chain refused SetMaximumFrameLatency; the game thread is paced without it");
            HANDLE slot = m_swap_chain->GetFrameLatencyWaitableObject();
            if (HANDLE old = m_present_slot.exchange(slot); old != nullptr)
                m_old_present_slots.push_back(old);
            m_factory->MakeWindowAssociation(m_hwnd, DXGI_MWA_NO_ALT_ENTER); // SDL handles fullscreen
            m_hdr_space_set = m_hdr && SetHdrColorSpace();
            return true;
        }

        // Frame generation on this GPU (FrameGenerationMax), once at start; the reason for each
        // SDK that is not available is logged.
        void ProbeFrameGeneration()
        {
            std::string why[3];
            m_fg_max[0] = Rhi::D3D12::FsrFrameGenMax(m_device.Get(), why[0]);
            m_fg_max[1] = Rhi::D3D12::XessFrameGenMax(m_device.Get(), m_queue.Get(), why[1]);
            if (m_streamline != nullptr)
                m_fg_max[2] = m_streamline->DlssFrameGenMax(why[2]);
            else
                why[2] = m_vendor_id == 0x10DE ? "Streamline is not loaded" : "not an NVIDIA GPU";
            static const char* kNames[3] = {"AMD FSR", "Intel XeSS", "NVIDIA DLSS"};
            for (int i = 0; i < 3; i++)
                if (m_fg_max[i] != 0)
                    LOG_GPU(INFO, "Frame generation: %s available, up to %ux", kNames[i], m_fg_max[i]);
                else
                    LOG_GPU(INFO, "Frame generation: %s unavailable: %s", kNames[i], why[i].c_str());
        }

        // The swap chain's teardown with frame generation (FrameGenBackend::Shutdown): GPU idle,
        // generation off, back buffers and swap chain released, then the SDK.
        void ReleaseSwapChain()
        {
            WaitIdle();
            if (m_framegen != nullptr)
                m_framegen->Shutdown();
            // Frames this swap chain showed since the statistics were last taken, kept for them.
            m_fg_stats.displayed_before += CountDisplayed();
            for (auto& b : m_back_buffers)
                b.Reset();
            m_swap_chain.Reset();
            {
                std::lock_guard lock(m_fg_mutex);
                m_framegen.reset();
            }
        }

    public:
        uint32_t FrameGenerationMax(Rhi::FrameGenKind kind) const override
        {
            return kind == Rhi::FrameGenKind::Off ? 0 : m_fg_max[size_t(kind) - 1];
        }
        Rhi::FrameGenKind FrameGeneration() const override { return m_fg_kind.load(); }

        bool SetFrameGeneration(Rhi::FrameGenKind kind, uint32_t factor) override
        {
            if (factor < 2)
                kind = Rhi::FrameGenKind::Off;
            if (kind == m_fg_kind.load() && (kind == Rhi::FrameGenKind::Off || factor == m_fg_factor))
                return true;
            if (m_open)
                return false; // between frames only
            static const char* kNames[4] = {"off", "AMD FSR", "Intel XeSS", "NVIDIA DLSS"};
            // Same SDK, other factor: changed in place where the backend allows (DLSS).
            if (kind != Rhi::FrameGenKind::Off && kind == m_fg_kind.load() && m_framegen != nullptr)
            {
                const uint32_t use = std::min(factor, FrameGenerationMax(kind));
                if (use < factor)
                    LOG_GPU(WARN, "Frame generation: %ux asked for, %s allows %ux here", factor, kNames[size_t(kind)], use);
                if (m_framegen->SetFactor(use))
                {
                    m_fg_factor = factor;
                    return true;
                }
            }
            std::unique_ptr<Rhi::D3D12::FrameGenBackend> backend;
            bool ok = true;
            if (kind != Rhi::FrameGenKind::Off)
            {
                const uint32_t max = FrameGenerationMax(kind);
                std::string error;
                if (max == 0)
                    error = "not available on this GPU (see the start of the log)";
                else
                {
                    const uint32_t use = std::min(factor, max);
                    if (use < factor)
                        LOG_GPU(WARN, "Frame generation: %ux asked for, %s allows %ux here", factor, kNames[size_t(kind)], max);
                    switch (kind)
                    {
                    case Rhi::FrameGenKind::Fsr:
                        backend = Rhi::D3D12::CreateFsrFrameGen(m_device.Get(), use, m_width, m_height, m_width, m_height,
                                                                uint32_t(m_back_format), m_hdr, error);
                        break;
                    case Rhi::FrameGenKind::Xess:
                        backend = Rhi::D3D12::CreateXessFrameGen(m_device.Get(), m_queue.Get(), use, error);
                        break;
                    default:
                        backend = Rhi::D3D12::CreateDlssFrameGen(m_streamline.get(), use, error);
                        break;
                    }
                }
                if (backend == nullptr)
                {
                    LOG_GPU(WARN, "Frame generation: %s not started: %s", kNames[size_t(kind)], error.c_str());
                    ok = false;
                    if (m_fg_kind == Rhi::FrameGenKind::Off)
                        return false; // nothing to change
                }
            }
            ReleaseSwapChain();
            {
                std::lock_guard lock(m_fg_mutex);
                m_framegen = std::move(backend);
            }
            if (m_framegen != nullptr && (!MakeSwapChain(m_width, m_height) || !CreateBackBufferViews()))
            {
                LOG_GPU(ERROR, "Frame generation: %s could not make its swap chain; the plain swap chain instead", kNames[size_t(kind)]);
                ReleaseSwapChain();
                ok = false;
            }
            if (m_framegen == nullptr && (!MakeSwapChain(m_width, m_height) || !CreateBackBufferViews()))
            {
                LOG_GPU(ERROR, "D3D12: the swap chain could not be made again");
                return false;
            }
            m_fg_kind = m_framegen != nullptr ? kind : Rhi::FrameGenKind::Off;
            m_fg_factor = m_framegen != nullptr ? factor : 0;
            m_fg_present_id = 0;
            m_fg_inputs_set = false;
            m_fg_stats.last_present_count = 0; // a new swap chain counts its presents from 0
            if (m_framegen != nullptr)
                LOG_GPU(INFO, "Frame generation: %s on, %ux (%u generated per rendered frame), %ux%u", m_framegen->Name().c_str(),
                        m_framegen->Factor(), m_framegen->Factor() - 1, m_width, m_height);
            else
                LOG_GPU(INFO, "Frame generation: off (the plain swap chain)");
            return ok;
        }

        void SetFrameGenerationInputs(const Rhi::FrameGenInputs* inputs) override
        {
            m_fg_inputs_set = inputs != nullptr;
            if (inputs != nullptr)
                m_fg_inputs = *inputs;
        }

        bool TakeFrameGenerationStats(Rhi::FrameGenStats& stats) override
        {
            stats = Rhi::FrameGenStats{};
            stats.rendered = m_fg_stats.rendered;
            stats.latency_ms = m_fg_stats.latency_n != 0 ? m_fg_stats.latency_sum / double(m_fg_stats.latency_n) : 0.0;
            stats.present_ms = m_fg_stats.rendered != 0 ? m_fg_stats.present_sum / double(m_fg_stats.rendered) : 0.0;
            stats.displayed = m_fg_stats.displayed_before + CountDisplayed();
            const uint64_t keep = m_fg_stats.last_present_count;
            m_fg_stats = FrameGenCounters{};
            m_fg_stats.last_present_count = keep;
            return true;
        }

    private:
        // Frames shown since the last call: the SDK's count where it keeps one (DLSS), else the
        // swap chain's own count of presents (frame statistics, where it keeps one). A new swap
        // chain counts from 0 (last_present_count is set to 0 with it).
        uint64_t CountDisplayed()
        {
            uint64_t displayed = 0;
            if (m_framegen != nullptr && m_framegen->TakeDisplayed(displayed))
                return displayed;
            if (m_swap_chain == nullptr)
                return 0;
            DXGI_FRAME_STATISTICS fs{};
            HRESULT hr = m_swap_chain->GetFrameStatistics(&fs);
            // The first call after a display change (a move to another display, the output format
            // switched, a resize) reports DISJOINT once; the next call has the statistics again.
            // Without asking again, that window counted none and the next one both windows' frames.
            if (hr == DXGI_ERROR_FRAME_STATISTICS_DISJOINT)
                hr = m_swap_chain->GetFrameStatistics(&fs);
            if (SUCCEEDED(hr))
            {
                if (fs.PresentCount >= m_fg_stats.last_present_count)
                    displayed = fs.PresentCount - m_fg_stats.last_present_count;
                m_fg_stats.last_present_count = fs.PresentCount;
            }
            return displayed;
        }

        // The frame's frame generation inputs (RecordFrameGeneration), into the open list before
        // it closes: the HUD-less colour drawn into a back-buffer-sized texture the way the
        // frame is presented (the black bars outside `rect`), then the SDK's per-frame work.
        void RecordFrameGeneration(const D3D12_VIEWPORT& vp, const void* blit_constants, uint32_t blit_size)
        {
            Rhi::D3D12::FrameGenFrame frame;
            const Rhi::D3D12::FrameGenFrame* pass = nullptr;
            const Rhi::FrameGenInputs& in = m_fg_inputs;
            PIXScopedEvent event(m_list.Get(), "Frame generation: inputs");
            if (m_fg_inputs_set && in.hudless != nullptr && in.depth != nullptr && in.motion != nullptr && vp.Width >= 1.0f &&
                vp.Height >= 1.0f)
            {
                if (m_fg_hudless == nullptr || m_fg_hudless->Width() != m_width || m_fg_hudless->Height() != m_height ||
                    static_cast<D3D12Texture&>(*m_fg_hudless).resource->GetDesc().Format != m_back_format)
                {
                    Rhi::TextureDesc td;
                    td.width = m_width;
                    td.height = m_height;
                    td.format = m_hdr ? Rhi::Format::R10G10B10A2_UNORM : Rhi::Format::R8G8B8A8_UNORM;
                    td.render_target = true;
                    td.clear_color[3] = 1.0f; // cleared to black (the bars)
                    td.name = "Frame generation: HUD-less colour (back buffer size)";
                    m_fg_hudless = CreateTexture(td);
                }
                if (m_fg_hudless != nullptr)
                {
                    auto& target = static_cast<D3D12Texture&>(*m_fg_hudless);
                    auto& hudless = static_cast<D3D12Texture&>(*in.hudless);
                    auto& depth = static_cast<D3D12Texture&>(*in.depth);
                    auto& motion = static_cast<D3D12Texture&>(*in.motion);
                    {
                        PIXScopedEvent blit(m_list.Get(), "Frame generation: HUD-less colour");
                        Use(target, D3D12_RESOURCE_STATE_RENDER_TARGET);
                        // The present pass's constants with the HUD-less colour as the source.
                        std::vector<uint8_t> constants(static_cast<const uint8_t*>(blit_constants),
                                                       static_cast<const uint8_t*>(blit_constants) + blit_size);
                        const uint32_t texture = TextureIndex(hudless, Rhi::Swizzle{});
                        std::memcpy(constants.data(), &texture, sizeof(texture));
                        TransitionPending();
                        const D3D12_CPU_DESCRIPTOR_HANDLE rtv = Rtv(uint32_t(target.rtv));
                        const float black[4] = {0, 0, 0, 1};
                        m_list->ClearRenderTargetView(rtv, black, 0, nullptr);
                        m_bound = {};
                        m_list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
                        const D3D12_RECT sc{0, 0, LONG(m_width), LONG(m_height)};
                        m_list->RSSetViewports(1, &vp);
                        m_list->RSSetScissorRects(1, &sc);
                        m_list->SetPipelineState(m_blit.Get());
                        m_list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                        SetConstants(Rhi::ConstantBlock::Shared, constants.data(), blit_size);
                        m_list->DrawInstanced(3, 1, 0, 0);
                    }
                    constexpr D3D12_RESOURCE_STATES read = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                    if (m_framegen->WantsUi())
                        RecordFrameGenUi(in, vp, blit_constants, blit_size, frame);
                    Use(target, read);
                    Use(depth, read);
                    Use(motion, read);
                    frame.hudless = target.resource.Get();
                    frame.depth = depth.resource.Get();
                    frame.motion = motion.resource.Get();
                    frame.rect[0] = uint32_t(std::lround(vp.TopLeftX));
                    frame.rect[1] = uint32_t(std::lround(vp.TopLeftY));
                    frame.rect[2] = std::min(uint32_t(std::lround(vp.Width)), m_width - frame.rect[0]);
                    frame.rect[3] = std::min(uint32_t(std::lround(vp.Height)), m_height - frame.rect[1]);
                    frame.back_width = m_width;
                    frame.back_height = m_height;
                    frame.inputs = &in;
                    pass = &frame;
                }
            }
            m_fg_frame_id = m_fg_kind == Rhi::FrameGenKind::Fsr ? ++m_fg_present_id : m_latency_frame.load();
            {
                PIXScopedEvent sdk(m_list.Get(), pass != nullptr ? "Frame generation: SDK inputs" : "Frame generation: paused (no 3D scene)");
                m_framegen->Frame(m_list.Get(), pass, m_fg_frame_id);
            }
            BindRootState();
            m_fg_inputs_set = false;
        }

        // The UI's colour and alpha for the SDK (FrameGenBackend::WantsUi), at the back buffer's
        // size: cleared to transparent, the HUD (in.ui: the presented colour, alpha the HUD mask)
        // drawn where the picture is and as it is (m_ui_blit), then this frame's overlay.
        void RecordFrameGenUi(const Rhi::FrameGenInputs& in, const D3D12_VIEWPORT& vp, const void* blit_constants, uint32_t blit_size,
                              Rhi::D3D12::FrameGenFrame& frame)
        {
            PIXScopedEvent event(m_list.Get(), "Frame generation: UI colour and alpha");
            if (m_fg_ui == nullptr || m_fg_ui->Width() != m_width || m_fg_ui->Height() != m_height)
            {
                Rhi::TextureDesc td;
                td.width = m_width;
                td.height = m_height;
                td.format = kFrameGenUiFormat;
                td.render_target = true;
                td.name = "Frame generation: UI colour and alpha";
                m_fg_ui = CreateTexture(td);
                if (m_fg_ui == nullptr)
                    return;
            }
            auto& target = static_cast<D3D12Texture&>(*m_fg_ui);
            Use(target, D3D12_RESOURCE_STATE_RENDER_TARGET);
            // The sources' views (each in a shader-readable state from here), before the barriers.
            const bool overlay = m_overlay_drawn && m_overlay_target != nullptr;
            const uint32_t ui_texture = in.ui != nullptr ? TextureIndex(*in.ui, Rhi::Swizzle{}) : 0;
            const uint32_t overlay_texture = overlay ? TextureIndex(*m_overlay_target, Rhi::Swizzle{}) : 0;
            TransitionPending();
            const D3D12_CPU_DESCRIPTOR_HANDLE rtv = Rtv(uint32_t(target.rtv));
            const float clear[4] = {0, 0, 0, 0};
            m_list->ClearRenderTargetView(rtv, clear, 0, nullptr);
            m_bound = {};
            m_list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
            m_list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            const D3D12_RECT sc{0, 0, LONG(m_width), LONG(m_height)};
            m_list->RSSetScissorRects(1, &sc);
            if (in.ui != nullptr)
            {
                std::vector<uint8_t> constants(static_cast<const uint8_t*>(blit_constants), static_cast<const uint8_t*>(blit_constants) + blit_size);
                std::memcpy(constants.data(), &ui_texture, sizeof(ui_texture));
                m_list->RSSetViewports(1, &vp);
                m_list->SetPipelineState(m_ui_blit.Get());
                SetConstants(Rhi::ConstantBlock::Shared, constants.data(), blit_size);
                m_list->DrawInstanced(3, 1, 0, 0);
            }
            if (overlay)
            {
                const struct
                {
                    uint32_t texture, sampler;
                    float paper_white, peak;
                } constants{overlay_texture, 0 /* point clamp */, m_paper_white, m_peak};
                const D3D12_VIEWPORT full{0.0f, 0.0f, float(m_width), float(m_height), 0.0f, 1.0f};
                m_list->RSSetViewports(1, &full);
                m_list->SetPipelineState(m_ui_overlay_blit.Get());
                SetConstants(Rhi::ConstantBlock::Shared, &constants, sizeof(constants));
                m_list->DrawInstanced(3, 1, 0, 0);
            }
            Use(target, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            frame.ui = target.resource.Get();
            frame.ui_format = uint32_t(kFrameGenUiDxgiFormat);
        }

        // Present markers: Reflex / PC Latency through Streamline, or XeLL while XeSS frame
        // generation runs.
        void MarkPresent(Rhi::LatencyMarker marker, uint64_t frame)
        {
            if (m_streamline != nullptr)
                m_streamline->Mark(marker, frame);
            std::lock_guard lock(m_fg_mutex);
            if (m_framegen != nullptr && m_framegen->OwnsLatency())
                m_framegen->MarkLatency(marker, frame);
        }

    public:

        std::string AdapterName() const override { return m_adapter_name; }
        Rhi::RenderCaps Capabilities() const override { return m_caps; }

        // The capability queries of render_caps.h. The newer ones are numbered as in the Agility
        // SDK 1.621 d3d12.h (D3D12_FEATURE_D3D12_OPTIONS22 = 65, D3D12_FEATURE_LINEAR_ALGEBRA_SUPPORT
        // = 77, D3D_SHADER_MODEL_6_10 = 0x6A, D3D12_RAYTRACING_TIER_1_2 = 12) because the build uses
        // the Windows SDK's headers, which predate them; a runtime that does not know a query
        // fails it, which reads as "not supported".
        void QueryCapabilities()
        {
            Rhi::RenderCaps& c = m_caps;
            c.api = "D3D12";
            c.adapter = m_adapter_name; // (vram_mb: set when the adapter was chosen)
            c.vendor = m_vendor_id == 0x10DE   ? Rhi::GpuVendor::Nvidia
                       : m_vendor_id == 0x1002 ? Rhi::GpuVendor::Amd
                       : m_vendor_id == 0x8086 ? Rhi::GpuVendor::Intel
                                               : Rhi::GpuVendor::Other;
            c.ray_tracing = m_device5 != nullptr;
            D3D12_FEATURE_DATA_D3D12_OPTIONS5 o5{};
            if (SUCCEEDED(CheckFeature(D3D12_FEATURE_D3D12_OPTIONS5, &o5, sizeof(o5))))
                c.dxr_tier = uint32_t(o5.RaytracingTier);
            // The highest shader model: ask for the newest this code knows, then lower until the
            // runtime accepts the question (an older runtime rejects models it has not heard of).
            for (uint32_t model = 0x6A; model >= 0x60 && c.shader_model == 0; model--)
            {
                D3D12_FEATURE_DATA_SHADER_MODEL sm{static_cast<D3D_SHADER_MODEL>(model)};
                if (SUCCEEDED(CheckFeature(D3D12_FEATURE_SHADER_MODEL, &sm, sizeof(sm))))
                    c.shader_model = uint32_t(sm.HighestShaderModel);
            }
            struct LinAlgSupport
            {
                UINT tier; // D3D12_LINEAR_ALGEBRA_TIER
            } linalg{};
            if (SUCCEEDED(CheckFeature(static_cast<D3D12_FEATURE>(77), &linalg, sizeof(linalg))))
                c.linalg_tier = linalg.tier;
            struct Options22
            {
                BOOL ser_actually_reorders, byte_offset_views;
                UINT max_1d_dispatch, max_1d_dispatch_mesh;
            } o22{};
            c.ser = c.omm = c.dxr_tier >= 12; // DXR 1.2: both are part of the tier
            if (c.ser && SUCCEEDED(CheckFeature(static_cast<D3D12_FEATURE>(65), &o22, sizeof(o22))))
                c.ser_reorders = o22.ser_actually_reorders != FALSE;
            // DXR 1.2 in use (graphics.ini OpacityMicromaps, RtSer; next start). Ray queries
            // that may meet triangles with opacity micromaps must be made with
            // D3D12_PIPELINE_STATE_FLAG_RAYQUERY_ALLOW_OPACITY_MICROMAPS_ON_PRE_SM69_SHADERS
            // (0x80 in the Agility SDK 1.621 d3d12.h; the translated and ray tracing shaders are
            // compiled for SM 6.5), else such a hit is undefined: every pipeline that can trace
            // gets it while they are on.
            const Port::Config& config = Port::Config::Get();
            c.omm_on = c.omm && config.opacity_micromaps && m_device5 != nullptr && m_compute_root != nullptr;
            c.ser_on = c.ser && config.rt_ser && m_device5 != nullptr && m_compute_root != nullptr;
            if (config.opacity_micromaps && !c.omm_on)
                LOG_GPU(INFO, "DXR 1.2: OpacityMicromaps = on, but this GPU or driver has no DXR tier 1.2; off");
            if (config.rt_ser && !c.ser_on)
                LOG_GPU(INFO, "DXR 1.2: RtSer = on, but this GPU or driver has no DXR tier 1.2; off");
            m_pso_flags = c.omm_on ? static_cast<D3D12_PIPELINE_STATE_FLAGS>(0x80) : D3D12_PIPELINE_STATE_FLAG_NONE;
            if (m_streamline != nullptr)
            {
                c.dlss = m_streamline->DlssSupported();
                c.dlss_rr = m_streamline->RayReconstructionSupported();
                c.dlss5_feature = m_streamline->Dlss5SlotFeature();
            }
            c.dlss5_files = !m_dlss5.files.empty();
            // The Agility SDK runtime is in use when D3D12Core.dll was loaded from the D3D12
            // folder next to the executable (condemned2_main.cpp exports D3D12SDKVersion).
            if (HMODULE core = GetModuleHandleW(L"D3D12Core.dll"); core != nullptr)
            {
                wchar_t path[MAX_PATH] = {};
                GetModuleFileNameW(core, path, MAX_PATH);
                wchar_t exe[MAX_PATH] = {};
                GetModuleFileNameW(nullptr, exe, MAX_PATH);
                const std::filesystem::path agility = std::filesystem::path(exe).parent_path() / "D3D12" / "D3D12Core.dll";
                std::error_code ec;
                if (std::filesystem::equivalent(std::filesystem::path(path), agility, ec))
                    c.agility_version = 621;
                LOG_GPU(INFO, "D3D12: runtime %s", Narrow(path).c_str());
            }
        }

        // Overlay: Dear ImGui's DX12 backend draws into m_overlay_target with its own root
        // signature and pipeline, using views from the last kOverlayViewCount slots of the
        // bindless heap (bound for the whole frame); the target is then blended over the back
        // buffer by m_overlay_blit (SDR or HDR10 output).
        bool InitOverlay() override
        {
            if (m_overlay_ready)
                return true;
            ImGui_ImplDX12_InitInfo info;
            info.Device = m_device.Get();
            info.CommandQueue = m_queue.Get();
            info.NumFramesInFlight = int(kFramesInFlight);
            info.RTVFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
            info.DSVFormat = DXGI_FORMAT_UNKNOWN;
            info.UserData = this;
            info.SrvDescriptorHeap = m_srv_heap.Get();
            info.SrvDescriptorAllocFn = [](ImGui_ImplDX12_InitInfo* i, D3D12_CPU_DESCRIPTOR_HANDLE* cpu, D3D12_GPU_DESCRIPTOR_HANDLE* gpu) {
                static_cast<D3D12Device*>(i->UserData)->AllocOverlayView(*cpu, *gpu);
            };
            info.SrvDescriptorFreeFn = [](ImGui_ImplDX12_InitInfo* i, D3D12_CPU_DESCRIPTOR_HANDLE cpu, D3D12_GPU_DESCRIPTOR_HANDLE) {
                static_cast<D3D12Device*>(i->UserData)->FreeOverlayView(cpu);
            };
            if (!CreateOverlayPipeline())
                return false;
            if (!ImGui_ImplDX12_Init(&info))
            {
                LOG_GPU(ERROR, "D3D12: Dear ImGui DX12 backend initialisation failed; no overlay");
                return false;
            }
            m_overlay_ready = true;
            return true;
        }

        void BeginOverlayFrame() override
        {
            if (!m_overlay_ready)
                return;
            ImGui_ImplDX12_NewFrame();
            ImGui::GetIO().DisplaySize = ImVec2(float(m_width), float(m_height));
        }

        void SetOverlay(ImDrawData* draw_data) override { m_overlay_data = m_overlay_ready ? draw_data : nullptr; }

        // Rhi::Upscaler over an SDK backend (d3d12_upscalers.h): moves the frame's textures into
        // the states the SDK takes, records it, then restores this device's root state.
        class Upscaler final : public Rhi::Upscaler
        {
        public:
            Upscaler(D3D12Device& device, std::unique_ptr<Rhi::D3D12::UpscalerBackend> backend)
                : m_owner(device), m_backend(std::move(backend))
            {
            }
            // The SDK frees resources the GPU may still use.
            ~Upscaler() override { m_owner.WaitIdle(); }
            const std::string& Name() const override { return m_backend->Name(); }
            void RenderSize(uint32_t& width, uint32_t& height) const override
            {
                width = m_backend->render_size[0];
                height = m_backend->render_size[1];
            }
            void MinRenderSize(uint32_t& width, uint32_t& height) const override
            {
                width = std::min(m_backend->min_render_size[0], m_backend->render_size[0]);
                height = std::min(m_backend->min_render_size[1], m_backend->render_size[1]);
                if (width == 0 || height == 0)
                    width = m_backend->render_size[0], height = m_backend->render_size[1];
            }
            bool Dispatch(const Rhi::UpscaleParams& p) override { return m_owner.DispatchUpscaler(*m_backend, p); }
            bool RayReconstruction() const override { return m_backend->ray_reconstruction; }

        private:
            D3D12Device& m_owner;
            std::unique_ptr<Rhi::D3D12::UpscalerBackend> m_backend;
        };

        std::unique_ptr<Rhi::FileStreamer> CreateFileStreamer() override { return Rhi::D3D12::CreateDirectStorageStreamer(); }

        std::unique_ptr<Rhi::Upscaler> CreateUpscaler(const Rhi::UpscalerDesc& desc) override
        {
            std::unique_ptr<Rhi::D3D12::UpscalerBackend> backend;
            switch (desc.kind)
            {
            case Rhi::UpscalerKind::Fsr:
                backend = Rhi::D3D12::CreateFsrUpscaler(m_device.Get(), desc);
                break;
            case Rhi::UpscalerKind::Xess:
                backend = Rhi::D3D12::CreateXessUpscaler(m_device.Get(), desc);
                break;
            case Rhi::UpscalerKind::Dlss:
                backend = Rhi::D3D12::CreateDlssUpscaler(m_streamline.get(), desc);
                break;
            }
            if (backend == nullptr)
                return nullptr;
            return std::make_unique<Upscaler>(*this, std::move(backend));
        }

        bool DispatchUpscaler(Rhi::D3D12::UpscalerBackend& backend, const Rhi::UpscaleParams& p)
        {
            if (p.colour == nullptr || p.depth == nullptr || p.motion == nullptr || p.output == nullptr || !EnsureOpen())
                return false;
            auto& colour = static_cast<D3D12Texture&>(*p.colour);
            auto& depth = static_cast<D3D12Texture&>(*p.depth);
            auto& motion = static_cast<D3D12Texture&>(*p.motion);
            auto& output = static_cast<D3D12Texture&>(*p.output);
            PIXScopedEvent event(m_list.Get(), backend.Name().c_str());
            TransitionPending();
            constexpr D3D12_RESOURCE_STATES read = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
            Use(colour, read);
            Use(depth, read);
            Use(motion, read);
            Use(output, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            Rhi::D3D12::UpscaleResources r{colour.resource.Get(), depth.resource.Get(), motion.resource.Get(), output.resource.Get()};
            if (backend.ray_reconstruction)
            {
                if (p.diffuse_albedo == nullptr || p.specular_albedo == nullptr || p.normal_roughness == nullptr)
                    return false;
                D3D12Texture* guides[3] = {&static_cast<D3D12Texture&>(*p.diffuse_albedo), &static_cast<D3D12Texture&>(*p.specular_albedo),
                                           &static_cast<D3D12Texture&>(*p.normal_roughness)};
                for (D3D12Texture* g : guides)
                    Use(*g, read);
                r.diffuse_albedo = guides[0]->resource.Get();
                r.specular_albedo = guides[1]->resource.Get();
                r.normal_roughness = guides[2]->resource.Get();
                if (p.specular_hit_distance != nullptr)
                {
                    auto& hit = static_cast<D3D12Texture&>(*p.specular_hit_distance);
                    Use(hit, read);
                    r.specular_hit_distance = hit.resource.Get();
                }
            }
            const bool ok = backend.Dispatch(m_list.Get(), r, p);
            BindRootState();
            return ok;
        }

        void UavBarrierAll()
        {
            D3D12_RESOURCE_BARRIER uav{};
            uav.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
            m_list->ResourceBarrier(1, &uav);
        }

        // The Neural Radiance Cache (Rhi::RadianceCache): the SDK's buffers, wrapped (in
        // UNORDERED_ACCESS, where the SDK keeps them) for the compute bindings.
        class RadianceCache final : public Rhi::RadianceCache
        {
        public:
            RadianceCache(D3D12Device& owner, std::unique_ptr<Rhi::D3D12::RadianceCacheBackend> backend)
                : m_owner(owner), m_backend(std::move(backend))
            {
                m_owner.m_radiance_backend = m_backend.get(); // its frame is closed after each submit (EndFrame)
            }
            ~RadianceCache() override
            {
                if (m_owner.m_radiance_backend == m_backend.get())
                    m_owner.m_radiance_backend = nullptr;
            }
            const std::string& Name() const override { return m_backend->Name(); }
            bool Configure(const Rhi::RadianceCacheSettings& settings) override
            {
                // The SDK frees and makes its buffers at once: nothing in flight may use them.
                // The commands recorded so far this frame go first (they may not).
                m_owner.WaitIdle();
                return m_backend->Configure(settings, m_owner.m_queue.Get());
            }
            void TrainingSize(uint32_t& width, uint32_t& height) const override { m_backend->TrainingSize(width, height); }
            void Constants(void* out) const override { m_backend->Constants(out); }
            bool BeginFrame(float max_radiance) override
            {
                if (m_owner.m_list4 == nullptr || !m_owner.EnsureOpen())
                    return false;
                PIXScopedEvent event(m_owner.m_list.Get(), "NRC: begin frame");
                m_owner.UavBarrierAll();
                const bool ok = m_backend->BeginFrame(m_owner.m_list4.Get(), m_owner.m_queue.Get(), max_radiance);
                m_owner.UavBarrierAll();
                m_owner.ForgetListState(); // the SDK set its own pipeline and bindings
                return ok;
            }
            Rhi::Buffer* ShaderBuffer(uint32_t index) override
            {
                if (index >= 6)
                    return nullptr;
                if (m_generation != m_backend->Generation())
                {
                    m_generation = m_backend->Generation();
                    for (uint32_t i = 0; i < 6; i++)
                    {
                        uint64_t size = 0;
                        ID3D12Resource* r = m_backend->ShaderBuffer(i, size);
                        m_buffers[i].reset();
                        if (r == nullptr)
                            continue;
                        auto b = std::make_unique<D3D12Buffer>();
                        b->resource = r;
                        b->size = uint32_t(std::min<uint64_t>(size, UINT32_MAX));
                        b->state = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
                        b->owner = m_owner.m_self;
                        m_buffers[i] = std::move(b);
                    }
                }
                return m_buffers[index].get();
            }
            bool QueryAndTrain() override
            {
                if (m_owner.m_list4 == nullptr || !m_owner.EnsureOpen())
                    return false;
                PIXScopedEvent event(m_owner.m_list.Get(), "NRC: query and train");
                m_owner.UavBarrierAll();
                const bool ok = m_backend->QueryAndTrain(m_owner.m_list4.Get());
                m_owner.UavBarrierAll();
                m_owner.ForgetListState(); // the SDK set its own pipeline and bindings
                return ok;
            }

        private:
            D3D12Device& m_owner;
            std::unique_ptr<Rhi::D3D12::RadianceCacheBackend> m_backend;
            std::unique_ptr<D3D12Buffer> m_buffers[6];
            uint64_t m_generation = UINT64_MAX;
        };

        std::unique_ptr<Rhi::RadianceCache> CreateRadianceCache(std::string& error) override
        {
            if (m_device5 == nullptr || m_list4 == nullptr)
            {
                error = "no DXR device";
                return nullptr;
            }
            auto backend = Rhi::D3D12::CreateNrcRadianceCache(m_device5.Get(), error);
            if (backend == nullptr)
                return nullptr;
            return std::make_unique<RadianceCache>(*this, std::move(backend));
        }

        void PrepareNeuralTextures(bool bc7) override
        {
            if (m_ntc_prepare.joinable())
                return;
            m_ntc_prepare = std::thread([this, bc7] {
                std::lock_guard<std::mutex> lock(m_ntc_mutex);
                const auto start = std::chrono::steady_clock::now();
                if (!MakeNtcDecoder())
                    return;
                std::string error;
                if (!m_ntc->Prepare(bc7, error))
                    LOG_GPU(WARN, "Neural textures: %s", error.c_str());
                else
                    LOG_GPU(INFO, "Neural textures: decoder%s ready in %.0f ms, ahead of the first .ntc file", bc7 ? " and BC7 encoder" : "",
                            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
            });
        }

        // The decoder, made once (under m_ntc_mutex). false without one.
        bool MakeNtcDecoder()
        {
            if (m_ntc == nullptr && !m_ntc_failed)
            {
                m_ntc = Rhi::D3D12::CreateNtcDecoder(m_device.Get(), m_queue.Get(), m_ntc_error);
                m_ntc_failed = m_ntc == nullptr;
                if (m_ntc != nullptr)
                    LOG_GPU(INFO, "Neural textures: %s", m_ntc->Name().c_str());
                else
                    LOG_GPU(WARN, "Neural textures: no decoder (%s); .ntc files are not used", m_ntc_error.c_str());
            }
            return m_ntc != nullptr;
        }

        bool DecodeNeuralTexture(const void* data, size_t size, bool bc7, Rhi::NeuralTextureImage& out, std::string& error) override
        {
            std::lock_guard<std::mutex> lock(m_ntc_mutex);
            if (!MakeNtcDecoder())
            {
                error = m_ntc_error;
                return false;
            }
            return m_ntc->Decode(data, size, bc7, out, error);
        }
        std::mutex m_ntc_mutex;   // the decoder: the warm-up thread and the decodes
        std::thread m_ntc_prepare; // PrepareNeuralTextures (joined in ~D3D12Device)
        std::unique_ptr<Rhi::D3D12::NeuralTextureDecoder> m_ntc;
        bool m_ntc_failed = false;
        std::string m_ntc_error;

        class RayDenoiser final : public Rhi::RayDenoiser
        {
        public:
            RayDenoiser(D3D12Device& owner, std::unique_ptr<Rhi::D3D12::RayDenoiserBackend> backend)
                : m_owner(owner), m_backend(std::move(backend))
            {
            }
            const std::string& Name() const override { return m_backend->Name(); }
            bool Denoise(const Rhi::RayDenoiseParams& p) override { return m_owner.DispatchRayDenoiser(*m_backend, p); }

        private:
            D3D12Device& m_owner;
            std::unique_ptr<Rhi::D3D12::RayDenoiserBackend> m_backend;
        };

        std::unique_ptr<Rhi::RayDenoiser> CreateRayDenoiser(const Rhi::RayDenoiserDesc& desc, std::string& error) override
        {
            auto backend = Rhi::D3D12::CreateFsrRayDenoiser(m_device.Get(), desc, error);
            if (backend == nullptr)
                return nullptr;
            return std::make_unique<RayDenoiser>(*this, std::move(backend));
        }

        bool DispatchRayDenoiser(Rhi::D3D12::RayDenoiserBackend& backend, const Rhi::RayDenoiseParams& p)
        {
            const bool specular = p.specular != nullptr;
            if (p.linear_depth == nullptr || p.motion == nullptr || p.normals == nullptr || p.diffuse_albedo == nullptr ||
                p.diffuse == nullptr || p.diffuse_out == nullptr ||
                (specular && (p.specular_albedo == nullptr || p.specular_out == nullptr)) || !EnsureOpen())
                return false;
            auto get = [](Rhi::Texture* t) { return t != nullptr ? &static_cast<D3D12Texture&>(*t) : nullptr; };
            D3D12Texture* in[7] = {get(p.linear_depth), get(p.motion), get(p.normals), get(p.diffuse_albedo),
                                   get(p.specular_albedo), get(p.diffuse), get(p.specular)};
            D3D12Texture* out[2] = {get(p.diffuse_out), get(p.specular_out)};
            PIXScopedEvent event(m_list.Get(), backend.Name().c_str());
            TransitionPending();
            constexpr D3D12_RESOURCE_STATES read = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
            for (D3D12Texture* t : in)
                if (t != nullptr)
                    Use(*t, read);
            for (D3D12Texture* t : out)
                if (t != nullptr)
                    Use(*t, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            auto res = [](D3D12Texture* t) { return t != nullptr ? t->resource.Get() : nullptr; };
            Rhi::D3D12::RayDenoiserBackend::Resources r;
            r.linear_depth = res(in[0]);
            r.motion = res(in[1]);
            r.normals = res(in[2]);
            r.diffuse_albedo = res(in[3]);
            r.specular_albedo = res(in[4]);
            r.diffuse = res(in[5]);
            r.specular = res(in[6]);
            r.diffuse_out = res(out[0]);
            r.specular_out = res(out[1]);
            const bool ok = backend.Dispatch(m_list.Get(), r, p);
            BindRootState();
            return ok;
        }

        bool LowLatencyAvailable() const override
        {
            return (m_streamline != nullptr && m_streamline->ReflexAvailable()) || m_antilag != nullptr;
        }
        void SetLowLatency(Rhi::LowLatencyMode mode) override
        {
            if (m_streamline != nullptr)
                m_streamline->SetReflexMode(mode);
            if (m_antilag != nullptr)
                m_antilag->SetEnabled(mode != Rhi::LowLatencyMode::Off); // Anti-Lag 2 has no Boost
        }
        // Frame pacing. Without it, the game thread was paced by Present blocking on the GPU
        // thread (the guest waits for each frame's GPU work after VdSwap), and at the refresh
        // rate with VSync on that block lasted two refreshes about every tenth frame, followed
        // by two frames that did not block (menu: 14 / 3.5 / 3.5 ms in place of 7). The game
        // thread now waits, before each frame's simulation, until the swap chain has room for
        // one more present (at most kMaxFrameLatency queued), so frames start one refresh apart.
        // Each wait is matched by a present: a frame whose present failed or has not happened
        // yet does not leave the game thread waiting on a slot that will not come.
        void LatencySleep(uint64_t frame) override
        {
            if (HANDLE slot = m_present_slot.load(); slot != nullptr && m_slot_waits < m_presents.load() + kMaxFrameLatency)
            {
                m_slot_waits++;
                if (WaitForSingleObjectEx(slot, 1000, TRUE) == WAIT_TIMEOUT && !m_slot_timeout_logged)
                {
                    m_slot_timeout_logged = true;
                    LOG_GPU(WARN, "D3D12: no present slot after 1 s (frame %llu); continuing", static_cast<unsigned long long>(frame));
                }
            }
            {
                std::lock_guard lock(m_fg_mutex);
                if (m_framegen != nullptr && m_framegen->OwnsLatency())
                {
                    m_framegen->LatencySleep(frame); // XeLL in place of Reflex / Anti-Lag 2
                    return;
                }
            }
            if (m_streamline != nullptr)
                m_streamline->Sleep(frame);
            if (m_antilag != nullptr)
                m_antilag->Update();
        }
        void MarkLatency(Rhi::LatencyMarker marker, uint64_t frame) override
        {
            if (marker == Rhi::LatencyMarker::RenderSubmitEnd)
                m_latency_frame = frame;
            if (marker == Rhi::LatencyMarker::SimulationStart)
                m_sim_start[frame % m_sim_start.size()] = {frame, std::chrono::steady_clock::now()};
            MarkPresent(marker, frame);
        }

        void TagHudLessColour(Rhi::Texture& colour, uint64_t frame) override
        {
            if (m_streamline == nullptr || !EnsureOpen())
                return; // VERIFIED_NOOP: no Streamline (logged at start)
            auto& t = static_cast<D3D12Texture&>(colour);
            TransitionPending();
            Use(t, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            TransitionPending();
            m_streamline->TagHudLessColour(m_list.Get(), t.resource.Get(), frame);
        }

        float GpuFrameMs() const override { return m_gpu_frame_ms.load(); }

        void TakeComputeWork(double& ms, uint32_t& count) override
        {
            ms = m_compute_work_ms;
            count = m_compute_work_count;
            m_compute_work_ms = 0;
            m_compute_work_count = 0;
        }

        bool QueryVideoMemory(uint64_t& used, uint64_t& budget) override
        {
            if (m_adapter3 == nullptr && FAILED(m_factory->EnumAdapterByLuid(m_device->GetAdapterLuid(), IID_PPV_ARGS(&m_adapter3))))
                return false;
            DXGI_QUERY_VIDEO_MEMORY_INFO info{};
            if (FAILED(m_adapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info)))
                return false;
            used = info.CurrentUsage;
            budget = info.Budget;
            return true;
        }

        bool EndFrame(Rhi::Texture* present, uint32_t sync_interval) override
        {
            if (!EnsureOpen())
                return false;
            CensusFrame();
            m_census_last = "the frame's start";
            const uint32_t back = m_swap_chain->GetCurrentBackBufferIndex();
            ID3D12Resource* back_buffer = m_back_buffers[back].Get();
            D3D12_VIEWPORT fg_vp{};
            struct
            {
                uint32_t texture, sampler;
                float paper_white, peak;
                float color[12];
                uint32_t ramp[4 + 256];
            } constants{};
            {
                PIXScopedEvent event(m_list.Get(), "Present");
                Barrier(back_buffer, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
                const D3D12_CPU_DESCRIPTOR_HANDLE rtv = Rtv(back);
                const float black[4] = {0, 0, 0, 1};
                const bool picture = present != nullptr && present->Width() != 0 && present->Height() != 0;
                // Fit with the aspect ratio kept.
                const float sx = picture ? float(m_width) / float(present->Width()) : 1.0f;
                const float sy = picture ? float(m_height) / float(present->Height()) : 1.0f;
                const float s = std::min(sx, sy);
                const float w = picture ? float(present->Width()) * s : 0.0f, h = picture ? float(present->Height()) * s : 0.0f;
                // Black where the picture does not cover (bars, or no picture yet). Only then:
                // the frame generation SDKs' back buffers have no optimised clear colour.
                if (!picture || std::lround(w) < LONG(m_width) || std::lround(h) < LONG(m_height))
                    m_list->ClearRenderTargetView(rtv, black, 0, nullptr);
                if (picture)
                {
                    constants.texture = TextureIndex(*present, Rhi::Swizzle{});
                    constants.sampler = m_linear_clamp;
                    constants.paper_white = m_paper_white;
                    constants.peak = m_peak;
                    std::memcpy(constants.color, m_color, sizeof(m_color));
                    std::memcpy(constants.ramp, m_ramp, sizeof(m_ramp));
                    constants.color[7] = m_hdr ? m_hdr_black : 0.0f;               // g_Color1.w
                    constants.color[11] = m_hdr && m_test_pattern ? 1.0f : 0.0f; // g_Color2.w
                    TransitionPending();
                    m_bound = {};
                    m_list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
                    const D3D12_VIEWPORT vp{(float(m_width) - w) * 0.5f, (float(m_height) - h) * 0.5f, w, h, 0.0f, 1.0f};
                    const D3D12_RECT sc{0, 0, LONG(m_width), LONG(m_height)};
                    m_list->RSSetViewports(1, &vp);
                    m_list->RSSetScissorRects(1, &sc);
                    m_list->SetPipelineState(m_blit.Get());
                    m_list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                    SetConstants(Rhi::ConstantBlock::Shared, &constants, sizeof(constants));
                    m_list->DrawInstanced(3, 1, 0, 0);
                    fg_vp = vp;
                }
                m_overlay_drawn = false;
                if (m_overlay_data != nullptr && m_overlay_data->CmdListsCount > 0)
                    DrawOverlay(rtv);
                m_overlay_data = nullptr;
                if (!m_capture_path.empty())
                {
                    Barrier(back_buffer, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
                    RecordBackBufferCopy(back_buffer);
                    Barrier(back_buffer, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_PRESENT);
                }
                else
                    Barrier(back_buffer, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
            }
            if (m_framegen != nullptr)
                RecordFrameGeneration(fg_vp, &constants, uint32_t(sizeof(constants)));
            PIXEndEvent(m_list.Get()); // "Frame"
            if (m_timestamps != nullptr)
            {
                m_list->EndQuery(m_timestamps.Get(), D3D12_QUERY_TYPE_TIMESTAMP, m_frame_slot * 2 + 1);
                m_list->ResolveQueryData(m_timestamps.Get(), D3D12_QUERY_TYPE_TIMESTAMP, m_frame_slot * 2, 2, m_timestamp_readback.Get(),
                                         uint64_t(m_frame_slot) * 16);
                m_frames[m_frame_slot].timed = true;
            }
            ResolveCounts();
            if (!Check(m_list->Close(), "CommandList::Close"))
                return false;
            m_open = false;
            ID3D12CommandList* lists[] = {m_list.Get()};
            m_queue->ExecuteCommandLists(1, lists);
            // The Neural Radiance Cache's frame ends once its commands are submitted, as the
            // SDK's EndFrame asks (NrcD3d12.h), not at the next frame's BeginFrame.
            if (m_radiance_backend != nullptr)
                m_radiance_backend->EndFrame(m_queue.Get());
            const uint64_t latency_frame = m_latency_frame.load();
            MarkPresent(Rhi::LatencyMarker::PresentStart, latency_frame);
            if (m_framegen != nullptr)
                m_framegen->BeforePresent(m_fg_frame_id);
            // The present mode, once and again when VSync is switched (as the Vulkan backend's
            // swap chain line says FIFO / immediate).
            if (const int mode = sync_interval != 0 ? 1 : m_tearing ? 2 : 3; mode != m_logged_present_mode)
            {
                m_logged_present_mode = mode;
                LOG_GPU(INFO, "D3D12: presenting %s", mode == 1   ? "with VSync (sync interval 1)"
                                                      : mode == 2 ? "without VSync, tearing allowed (VRR follows the frame rate)"
                                                                  : "without VSync (tearing not supported: the compositor's rate)");
            }
            const auto present_start = std::chrono::steady_clock::now();
            const HRESULT result =
                m_swap_chain->Present(sync_interval, sync_interval == 0 && m_tearing ? DXGI_PRESENT_ALLOW_TEARING : 0);
            const auto present_end = std::chrono::steady_clock::now();
            DrainDebugMessages();
            m_presents.fetch_add(1);
            MarkPresent(Rhi::LatencyMarker::PresentEnd, latency_frame);
            // Frame generation statistics (TakeFrameGenerationStats): rendered frames, the
            // Present call's time and the time from the frame's simulation start to its present.
            m_fg_stats.rendered++;
            m_fg_stats.present_sum += std::chrono::duration<double, std::milli>(present_end - present_start).count();
            {
                const auto& start = m_sim_start[latency_frame % m_sim_start.size()];
                if (start.first == latency_frame && start.second.time_since_epoch().count() != 0)
                {
                    m_fg_stats.latency_sum += std::chrono::duration<double, std::milli>(present_end - start.second).count();
                    m_fg_stats.latency_n++;
                }
            }
            Frame& f = m_frames[m_frame_slot];
            f.fence_value = ++m_fence_counter;
            m_queue->Signal(m_fence.Get(), f.fence_value);
            m_frame_slot = (m_frame_slot + 1) % kFramesInFlight;
            if (m_capture_buffer)
                WriteBackBufferCapture(f.fence_value);
            // New pipelines are written to the disk cache at most every 300 frames (and at exit).
            if ((m_library_dirty || m_manifest_dirty || m_compute_dirty) && ++m_frames_since_save >= 300)
                SavePipelineLibrary(), m_frames_since_save = 0;
            if (result == DXGI_ERROR_DEVICE_REMOVED || result == DXGI_ERROR_DEVICE_RESET)
            {
                LOG_GPU(ERROR, "D3D12: device lost on Present (reason 0x%08lX)",
                        static_cast<unsigned long>(m_device->GetDeviceRemovedReason()));
                return false;
            }
            return Check(result, "Present");
        }

        // ReadTexture closes and submits the open frame list; the next call reopens it (EnsureOpen).
        bool CanReadTextureInFrame() const override { return true; }

        bool ReadTexture(Rhi::Texture& texture, std::vector<uint8_t>& rgba) override
        {
            auto& t = static_cast<D3D12Texture&>(texture);
            if (t.format != Rhi::Format::R8G8B8A8_UNORM || t.kind != Rhi::TextureKind::Texture2D || !EnsureOpen())
                return false;
            D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
            UINT64 bytes = 0;
            const D3D12_RESOURCE_DESC rd = t.resource->GetDesc();
            m_device->GetCopyableFootprints(&rd, 0, 1, 0, &footprint, nullptr, nullptr, &bytes);
            D3D12_HEAP_PROPERTIES heap{};
            heap.Type = D3D12_HEAP_TYPE_READBACK;
            D3D12_RESOURCE_DESC bd{};
            bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            bd.Width = bytes;
            bd.Height = 1;
            bd.DepthOrArraySize = 1;
            bd.MipLevels = 1;
            bd.SampleDesc.Count = 1;
            bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            ComPtr<ID3D12Resource> buffer;
            if (!Check(m_device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                         IID_PPV_ARGS(&buffer)),
                       "CreateCommittedResource (readback)"))
                return false;
            Use(t, D3D12_RESOURCE_STATE_COPY_SOURCE);
            D3D12_TEXTURE_COPY_LOCATION dst{buffer.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, {}};
            dst.PlacedFootprint = footprint;
            D3D12_TEXTURE_COPY_LOCATION src{t.resource.Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}};
            src.SubresourceIndex = 0;
            m_list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
            PIXEndEvent(m_list.Get()); // "Frame"
            ResolveCounts();
            if (!Check(m_list->Close(), "CommandList::Close"))
                return false;
            m_open = false;
            ID3D12CommandList* lists[] = {m_list.Get()};
            m_queue->ExecuteCommandLists(1, lists);
            WaitIdle();
            void* mapped = nullptr;
            if (!Check(buffer->Map(0, nullptr, &mapped), "Map (readback)"))
                return false;
            rgba.resize(size_t(t.width) * t.height * 4);
            for (uint32_t y = 0; y < t.height; y++)
                memcpy(rgba.data() + size_t(y) * t.width * 4, static_cast<const uint8_t*>(mapped) + footprint.Offset + size_t(y) * footprint.Footprint.RowPitch,
                       size_t(t.width) * 4);
            buffer->Unmap(0, nullptr);
            return true;
        }

        void CaptureNextPresent(const std::string& path) override
        {
            m_capture_path = path;
        }

        // Present with a capture requested: copy the back buffer (COPY_SOURCE) to a readback buffer.
        void RecordBackBufferCopy(ID3D12Resource* back_buffer)
        {
            const D3D12_RESOURCE_DESC rd = back_buffer->GetDesc();
            UINT64 bytes = 0;
            m_device->GetCopyableFootprints(&rd, 0, 1, 0, &m_capture_footprint, nullptr, nullptr, &bytes);
            D3D12_HEAP_PROPERTIES heap{};
            heap.Type = D3D12_HEAP_TYPE_READBACK;
            D3D12_RESOURCE_DESC bd{};
            bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            bd.Width = bytes;
            bd.Height = 1;
            bd.DepthOrArraySize = 1;
            bd.MipLevels = 1;
            bd.SampleDesc.Count = 1;
            bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            if (!Check(m_device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                         IID_PPV_ARGS(&m_capture_buffer)),
                       "CreateCommittedResource (capture)"))
            {
                m_capture_path.clear();
                return;
            }
            D3D12_TEXTURE_COPY_LOCATION dst{m_capture_buffer.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, {}};
            dst.PlacedFootprint = m_capture_footprint;
            D3D12_TEXTURE_COPY_LOCATION src{back_buffer, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}};
            src.SubresourceIndex = 0;
            m_list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
        }

        // After that frame's submit: wait for it and write the file (format in rhi.h).
        void WriteBackBufferCapture(uint64_t fence_value)
        {
            WaitForFence(fence_value);
            const std::string path = std::move(m_capture_path);
            m_capture_path.clear();
            ComPtr<ID3D12Resource> buffer = std::move(m_capture_buffer);
            void* mapped = nullptr;
            if (!Check(buffer->Map(0, nullptr, &mapped), "Map (capture)"))
                return;
            const auto& fp = m_capture_footprint.Footprint;
            std::ofstream out(path, std::ios::binary);
            const uint32_t header[5] = {0x46554242u /* "BBUF" */, fp.Width, fp.Height, uint32_t(fp.Format), m_hdr ? 1u : 0u};
            const float levels[2] = {m_paper_white, m_peak};
            out.write(reinterpret_cast<const char*>(header), sizeof(header));
            out.write(reinterpret_cast<const char*>(levels), sizeof(levels));
            for (uint32_t y = 0; y < fp.Height; y++)
                out.write(static_cast<const char*>(mapped) + m_capture_footprint.Offset + size_t(y) * fp.RowPitch, std::streamsize(fp.Width) * 4);
            buffer->Unmap(0, nullptr);
            if (out)
                LOG_GPU(INFO, "D3D12: back buffer %ux%u (format %u, %s) written to %s", fp.Width, fp.Height, unsigned(fp.Format),
                        m_hdr ? "HDR10" : "SDR", path.c_str());
            else
                LOG_GPU(ERROR, "D3D12: back buffer capture %s could not be written", path.c_str());
        }

        void PushMarker(const char* name) override
        {
            if (EnsureOpen())
            {
                if (m_census && m_marker_depth == 0)
                {
                    m_census_last = CensusName(name);
                    m_census_names.insert(m_census_last);
                }
                PIXBeginEvent(m_list.Get(), name);
                m_marker_depth++;
            }
        }

        void PopMarker() override
        {
            if (m_open)
                PIXEndEvent(m_list.Get());
            if (m_marker_depth > 0)
                m_marker_depth--;
        }

        // Every ray-tracing, denoiser and upscaler dispatch sits inside a debug marker (CLAUDE.md
        // §14): one that does not is logged once by name.
        void CheckMarked(const std::string& what)
        {
            if (m_marker_depth == 0 && m_unmarked.insert(what).second)
                LOG_GPU(WARN, "GPU work outside a debug marker: %s", what.empty() ? "(unnamed)" : what.c_str());
        }

        // The GPU marker log (environment DOWNPOUR_GPU_MARKER_LOG=1, for checking CLAUDE.md §14 without
        // a capture tool; it also turns on the per-draw markers, as a capture tool does): every
        // draw, dispatch, clear, copy, upload and structure build the frame records is counted,
        // with those outside any debug marker, and the outermost markers' names are listed
        // (cut at their first digit). The device's own passes (the upscalers, denoisers, NRC, frame
        // generation, the overlay and Present) record inside their own PIX events.
        static bool CensusWanted()
        {
            static const bool wanted = [] {
                char* v = nullptr;
                size_t length = 0;
                const bool on = _dupenv_s(&v, &length, "DOWNPOUR_GPU_MARKER_LOG") == 0 && v != nullptr && v[0] == '1';
                free(v);
                return on;
            }();
            return wanted;
        }
        static std::string CensusName(const char* name)
        {
            // Cut at the first digit ("Draw 12: prim 4, ...", "Resolve (0,0)-(640,480) to ...").
            std::string n(name != nullptr ? name : "");
            const size_t digit = n.find_first_of("0123456789");
            if (digit != std::string::npos)
                n = n.substr(0, digit) + "...";
            return n;
        }
        void Census(const char* kind)
        {
            if (!m_census)
                return;
            m_census_counts[kind]++;
            if (m_marker_depth == 0)
            {
                m_census_outside++;
                if (m_census_outside_kinds.insert(std::string(kind) + " after " + m_census_last).second)
                    LOG_GPU(WARN, "GPU marker log: a %s outside any debug marker (frame %llu, after \"%s\")", kind,
                            static_cast<unsigned long long>(m_census_frames), m_census_last.c_str());
            }
        }
        void CensusFrame()
        {
            if (!m_census)
                return;
            if ((++m_census_frames % 1800) != 0)
                return;
            std::string kinds, names;
            uint64_t total = 0;
            for (const auto& [kind, count] : m_census_counts)
            {
                total += count;
                kinds += (kinds.empty() ? "" : ", ") + std::to_string(count) + " " + kind;
            }
            for (const std::string& n : m_census_names)
                names += (names.empty() ? "" : "; ") + n;
            LOG_GPU(INFO, "GPU marker log: frames %llu-%llu: %llu commands (%s), %llu outside any debug marker; outermost markers: %s",
                    static_cast<unsigned long long>(m_census_frames - 1799), static_cast<unsigned long long>(m_census_frames),
                    static_cast<unsigned long long>(total), kinds.c_str(), static_cast<unsigned long long>(m_census_outside),
                    names.c_str());
            m_census_counts.clear();
            m_census_outside = 0;
        }

        bool Resize(uint32_t width, uint32_t height) override
        {
            if (width == 0 || height == 0 || (width == m_width && height == m_height))
                return true;
            if (m_open)
                return false; // only between frames
            if (m_framegen != nullptr)
            {
                // Frame generation: the SDK's swap chain made again at the new size (DLSS-G and
                // XeSS-FG want generation off around a resize; FSR's context has the size).
                // The plain swap chain is made at the new size, so that it is right if the SDK
                // then refuses.
                const Rhi::FrameGenKind kind = m_fg_kind.load();
                const uint32_t factor = m_fg_factor;
                const uint32_t old_width = m_width, old_height = m_height;
                m_width = width;
                m_height = height;
                if (!SetFrameGeneration(Rhi::FrameGenKind::Off, 0))
                {
                    m_width = old_width;
                    m_height = old_height;
                    return false;
                }
                SetFrameGeneration(kind, factor);
                LOG_GPU(INFO, "D3D12 back buffers resized to %ux%u (frame generation swap chain made again)", width, height);
                return true;
            }
            WaitIdle();
            for (auto& b : m_back_buffers)
                b.Reset();
            if (!Check(m_swap_chain->ResizeBuffers(kBackBufferCount, width, height, m_back_format, SwapChainFlags()), "ResizeBuffers") ||
                !CreateBackBufferViews())
                return false;
            m_width = width;
            m_height = height;
            LOG_GPU(INFO, "D3D12 back buffers resized to %ux%u", width, height);
            return true;
        }

        // On-disk caches in dir: compiled DXIL per translated shader (shaders/<hash>.dxil, keyed
        // by the HLSL) and an ID3D12PipelineLibrary of every pipeline created
        // (pipelines.d3d12lib, rebuilt when the driver or adapter changes), so a later run
        // neither recompiles shaders nor rebuilds pipeline state objects (CLAUDE.md §5.3).
        void OpenDiskCache(const std::string& dir)
        {
            if (dir.empty())
                return;
            std::error_code ec;
            m_cache_dir = std::filesystem::path(std::u8string(dir.begin(), dir.end())); // UTF-8 (SDL_GetBasePath)
            // Pipelines made with the opacity micromap flag are kept apart from those without:
            // a library entry loads only with the description it was stored with.
            if (m_pso_flags != D3D12_PIPELINE_STATE_FLAG_NONE)
                m_cache_dir /= "omm";
            std::filesystem::create_directories(m_cache_dir / "shaders", ec);
            if (ec)
            {
                LOG_GPU(WARN, "D3D12: shader cache folder %s could not be created (%s); no disk cache", dir.c_str(), ec.message().c_str());
                m_cache_dir.clear();
                return;
            }
            ComPtr<ID3D12Device1> device1;
            if (FAILED(m_device.As(&device1)))
            {
                LOG_GPU(WARN, "D3D12: ID3D12Device1 not available; pipelines are not cached on disk");
                return;
            }
            if (ManifestIsCurrent())
            {
                std::ifstream in(m_cache_dir / "pipelines.d3d12lib", std::ios::binary);
                m_library_blob.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
            }
            else if (std::filesystem::exists(m_cache_dir / "pipelines.d3d12lib", ec))
                LOG_GPU(INFO, "D3D12: pipeline cache is from another version; rebuilding it");
            HRESULT hr = E_FAIL;
            if (!m_library_blob.empty())
            {
                hr = device1->CreatePipelineLibrary(m_library_blob.data(), m_library_blob.size(), IID_PPV_ARGS(&m_library));
                if (FAILED(hr))
                    LOG_GPU(INFO, "D3D12: pipeline cache not usable (0x%08lX: driver or adapter changed?); rebuilding it",
                            static_cast<unsigned long>(hr));
            }
            if (FAILED(hr))
            {
                m_library_blob.clear();
                if (!Check(device1->CreatePipelineLibrary(nullptr, 0, IID_PPV_ARGS(&m_library)), "CreatePipelineLibrary"))
                    m_library.Reset();
            }
            LOG_GPU(INFO, "D3D12: disk cache in %s (pipeline library %zu bytes loaded)", dir.c_str(), m_library_blob.size());
            const bool loaded = m_library != nullptr && !m_library_blob.empty();
            std::vector<ManifestEntry> entries = loaded ? LoadManifest() : std::vector<ManifestEntry>{};
            StartPrebuild(std::move(entries), loaded ? LoadComputeManifest() : std::vector<ComputeEntry>{});
        }

        // Shader pre-compilation (CLAUDE.md §5.3). pipelines.manifest lists every pipeline in
        // the pipeline library with what is needed to rebuild its description: the DXIL of its
        // shaders (deduplicated), its input layout and its fixed state. At launch a background
        // thread reads the DXIL cache into memory and loads every listed pipeline from the
        // library, so the first draw that needs one finds it ready instead of stalling the frame.
        // A first run (no cache yet) still compiles each shader when it is first drawn.
        static constexpr uint32_t kManifestMagic = 0x4D4F5343; // "CSOM"
        // Cached pipelines are only valid with the root signature they were made with: 2 since
        // the b3 previous-constants parameter, 3 since stream output is allowed, 4 since the
        // ray-traced reflections' parameters (t0-t2 space5, b5 space4; the capture pipelines'
        // stream output has two entries). It is part of each pipeline's library name and of the
        // manifest's version, and a manifest of another version discards the pipeline library
        // with it (its pipelines could not be loaded).
        static constexpr uint32_t kRootSignatureVersion = 4;
        static constexpr uint32_t kManifestVersion = kRootSignatureVersion;

        struct ManifestState // the fixed-state fields of D3D12_GRAPHICS_PIPELINE_STATE_DESC hashed into the library name
        {
            D3D12_BLEND_DESC blend;
            UINT sample_mask;
            D3D12_RASTERIZER_DESC rasterizer;
            D3D12_DEPTH_STENCIL_DESC depth_stencil;
            D3D12_PRIMITIVE_TOPOLOGY_TYPE topology_type;
            UINT render_targets;
            DXGI_FORMAT rtv_formats[8];
            DXGI_FORMAT dsv_format;
            DXGI_SAMPLE_DESC sample;
        };

        struct ManifestEntry
        {
            uint64_t name = 0, vs = 0, ps = 0;             // library name; XXH3 of the VS and PS DXIL (ps 0: stream output, no PS)
            std::vector<std::array<uint32_t, 4>> elements; // semantic index, format, slot, offset
            ManifestState state{};
        };

        using ShaderBlobs = std::unordered_map<uint64_t, std::shared_ptr<const std::vector<uint8_t>>>; // XXH3 of DXIL -> DXIL

        // compute.manifest: the compute pipelines in the library (ray tracing, NRD, Photo Mode),
        // each with its DXIL and root signature (both kept by XXH3, deduplicated). Their
        // library names hash both, so a changed root signature makes new names; entries made
        // with the bindless compute root of another version are skipped.
        static constexpr uint32_t kComputeManifestMagic = 0x504D4F43; // "COMP"
        static constexpr uint32_t kComputeManifestVersion = 1;
        struct ComputeEntry
        {
            uint64_t name = 0, cs = 0, root = 0; // library name; XXH3 of the DXIL and of the root signature blob
            uint32_t bindless = 0;              // 1: made with m_compute_root (CreateComputePipeline), 0: fixed bindings
        };

        static uint64_t ComputeName(uint64_t root, const void* cs, size_t size)
        {
            XXH3_state_t* state = XXH3_createState();
            XXH3_64bits_reset(state);
            const char tag[] = "compute";
            XXH3_64bits_update(state, tag, sizeof(tag));
            XXH3_64bits_update(state, &root, sizeof(root));
            XXH3_64bits_update(state, cs, size);
            const uint64_t name = XXH3_64bits_digest(state);
            XXH3_freeState(state);
            return name;
        }

        std::vector<ComputeEntry> LoadComputeManifest()
        {
            std::vector<ComputeEntry> entries;
            std::ifstream in(m_cache_dir / "compute.manifest", std::ios::binary);
            if (!in)
                return entries;
            auto u32 = [&in]() { uint32_t v = 0; in.read(reinterpret_cast<char*>(&v), sizeof(v)); return v; };
            auto u64 = [&in]() { uint64_t v = 0; in.read(reinterpret_cast<char*>(&v), sizeof(v)); return v; };
            if (u32() != kComputeManifestMagic || u32() != kComputeManifestVersion)
            {
                LOG_GPU(INFO, "D3D12: compute pipeline manifest is from another version; rebuilding it");
                return entries;
            }
            ShaderBlobs blobs;
            for (uint32_t i = 0, n = u32(); i < n && in; ++i)
            {
                const uint64_t hash = u64();
                const uint32_t size = u32();
                if (!in || size > (64u << 20))
                    break;
                auto bytes = std::make_shared<std::vector<uint8_t>>(size);
                in.read(reinterpret_cast<char*>(bytes->data()), size);
                blobs[hash] = std::move(bytes);
            }
            for (uint32_t i = 0, n = u32(); i < n && in; ++i)
            {
                ComputeEntry e;
                e.name = u64();
                e.cs = u64();
                e.root = u64();
                e.bindless = u32();
                if (!in || blobs.count(e.cs) == 0 || blobs.count(e.root) == 0)
                    break;
                entries.push_back(e);
            }
            if (!in)
            {
                LOG_GPU(WARN, "D3D12: compute pipeline manifest is damaged; kept %zu entries", entries.size());
                m_compute_dirty = true;
            }
            std::lock_guard lock(m_library_mutex);
            for (const auto& e : entries)
            {
                m_compute_names.insert(e.name);
                m_compute_entries.push_back(e);
                m_compute_blobs[e.cs] = blobs[e.cs];
                m_compute_blobs[e.root] = blobs[e.root];
            }
            return entries;
        }

        // Called with m_library_mutex held.
        void RecordCompute(uint64_t name, uint64_t root, const std::shared_ptr<const std::vector<uint8_t>>& root_blob, const void* cs,
                           size_t size)
        {
            if (!m_compute_names.insert(name).second)
                return;
            ComputeEntry e;
            e.name = name;
            e.root = root;
            e.cs = XXH3_64bits(cs, size);
            e.bindless = root == m_compute_root_hash ? 1 : 0;
            auto& slot = m_compute_blobs[e.cs];
            if (slot == nullptr)
            {
                const auto* bytes = static_cast<const uint8_t*>(cs);
                slot = std::make_shared<const std::vector<uint8_t>>(bytes, bytes + size);
            }
            m_compute_blobs[root] = root_blob;
            m_compute_entries.push_back(e);
            m_compute_dirty = true;
        }

        // Called with m_library_mutex held.
        void SaveComputeManifest()
        {
            if (!m_compute_dirty || m_cache_dir.empty())
                return;
            const auto path = m_cache_dir / "compute.manifest", temp = m_cache_dir / "compute.manifest.tmp";
            {
                std::ofstream out(temp, std::ios::binary | std::ios::trunc);
                auto u32 = [&out](uint32_t v) { out.write(reinterpret_cast<const char*>(&v), sizeof(v)); };
                auto u64 = [&out](uint64_t v) { out.write(reinterpret_cast<const char*>(&v), sizeof(v)); };
                u32(kComputeManifestMagic);
                u32(kComputeManifestVersion);
                u32(uint32_t(m_compute_blobs.size()));
                for (const auto& [hash, bytes] : m_compute_blobs)
                {
                    u64(hash);
                    u32(uint32_t(bytes->size()));
                    out.write(reinterpret_cast<const char*>(bytes->data()), std::streamsize(bytes->size()));
                }
                u32(uint32_t(m_compute_entries.size()));
                for (const auto& e : m_compute_entries)
                {
                    u64(e.name);
                    u64(e.cs);
                    u64(e.root);
                    u32(e.bindless);
                }
                if (!out)
                {
                    LOG_GPU(WARN, "D3D12: compute pipeline manifest could not be written");
                    return;
                }
            }
            std::error_code ec;
            std::filesystem::rename(temp, path, ec);
            if (ec)
                LOG_GPU(WARN, "D3D12: compute pipeline manifest could not be replaced (%s)", ec.message().c_str());
            m_compute_dirty = false;
        }

        // The root signature of a serialized blob, made once (fixed-binding compute pipelines,
        // so that the prebuild and CreateFixedComputePipeline share it). Thread-safe.
        ComPtr<ID3D12RootSignature> FixedRoot(uint64_t hash, const void* blob, size_t size)
        {
            std::lock_guard lock(m_prebuilt_mutex);
            auto& root = m_fixed_roots[hash];
            if (root == nullptr && FAILED(m_device->CreateRootSignature(0, blob, size, IID_PPV_ARGS(&root))))
                root.Reset();
            return root;
        }

        // A compute pipeline: taken from the prebuild, else loaded from the library, else
        // created (and stored in the library and compute.manifest). GPU thread.
        ComPtr<ID3D12PipelineState> ComputeState(ID3D12RootSignature* root, uint64_t root_hash,
                                                 const std::shared_ptr<const std::vector<uint8_t>>& root_blob, const void* cs, size_t size)
        {
            D3D12_COMPUTE_PIPELINE_STATE_DESC pd{};
            pd.Flags = m_pso_flags; // opacity micromaps for ray queries (QueryCapabilities)
            pd.pRootSignature = root;
            pd.CS = {cs, size};
            ComPtr<ID3D12PipelineState> state;
            if (m_library == nullptr)
            {
                if (!Check(m_device->CreateComputePipelineState(&pd, IID_PPV_ARGS(&state)), "CreateComputePipelineState"))
                    state.Reset();
                return state;
            }
            const uint64_t name = ComputeName(root_hash, cs, size);
            wchar_t library_name[24];
            swprintf(library_name, 24, L"c%016llx", static_cast<unsigned long long>(name));
            {
                std::lock_guard lock(m_prebuilt_mutex);
                if (auto it = m_prebuilt.find(name); it != m_prebuilt.end())
                {
                    state = std::move(it->second);
                    m_prebuilt.erase(it);
                    m_library_hits++, m_prebuilt_hits++;
                    return state;
                }
            }
            {
                std::lock_guard lock(m_library_mutex);
                if (m_compute_names.count(name) != 0 && SUCCEEDED(m_library->LoadComputePipeline(library_name, &pd, IID_PPV_ARGS(&state))))
                {
                    m_library_hits++;
                    return state;
                }
            }
            if (!Check(m_device->CreateComputePipelineState(&pd, IID_PPV_ARGS(&state)), "CreateComputePipelineState"))
                return nullptr;
            std::lock_guard lock(m_library_mutex);
            if (SUCCEEDED(m_library->StorePipeline(library_name, state.Get())))
                m_library_misses++, m_library_dirty = true;
            RecordCompute(name, root_hash, root_blob, cs, size);
            return state;
        }

        static ManifestState StateOf(const D3D12_GRAPHICS_PIPELINE_STATE_DESC& pd)
        {
            ManifestState m{};
            m.blend = pd.BlendState;
            m.sample_mask = pd.SampleMask;
            m.rasterizer = pd.RasterizerState;
            m.depth_stencil = pd.DepthStencilState;
            m.topology_type = pd.PrimitiveTopologyType;
            m.render_targets = pd.NumRenderTargets;
            std::memcpy(m.rtv_formats, pd.RTVFormats, sizeof(m.rtv_formats));
            m.dsv_format = pd.DSVFormat;
            m.sample = pd.SampleDesc;
            return m;
        }

        // Reads pipelines.manifest into m_manifest_*; returns its entries for the prebuild. A
        // missing file, or one from another version, yields nothing and is rewritten as
        // pipelines are created; a damaged one keeps the entries read before the damage.
        // The manifest's header is this version's (its pipeline library can be used).
        bool ManifestIsCurrent() const
        {
            std::ifstream in(m_cache_dir / "pipelines.manifest", std::ios::binary);
            uint32_t header[3] = {};
            in.read(reinterpret_cast<char*>(header), sizeof(header));
            return in && header[0] == kManifestMagic && header[1] == kManifestVersion && header[2] == sizeof(ManifestState);
        }

        std::vector<ManifestEntry> LoadManifest()
        {
            std::vector<ManifestEntry> entries;
            std::ifstream in(m_cache_dir / "pipelines.manifest", std::ios::binary);
            if (!in)
                return entries;
            auto u32 = [&in]() { uint32_t v = 0; in.read(reinterpret_cast<char*>(&v), sizeof(v)); return v; };
            auto u64 = [&in]() { uint64_t v = 0; in.read(reinterpret_cast<char*>(&v), sizeof(v)); return v; };
            if (u32() != kManifestMagic || u32() != kManifestVersion || u32() != sizeof(ManifestState))
            {
                LOG_GPU(INFO, "D3D12: pipeline manifest is from another version; rebuilding it");
                return entries;
            }
            ShaderBlobs shaders;
            for (uint32_t i = 0, n = u32(); i < n && in; ++i)
            {
                const uint64_t hash = u64();
                const uint32_t size = u32();
                if (!in || size > (64u << 20))
                    break;
                auto bytes = std::make_shared<std::vector<uint8_t>>(size);
                in.read(reinterpret_cast<char*>(bytes->data()), size);
                shaders[hash] = std::move(bytes);
            }
            for (uint32_t i = 0, n = u32(); i < n && in; ++i)
            {
                ManifestEntry e;
                e.name = u64();
                e.vs = u64();
                e.ps = u64();
                const uint32_t count = u32();
                if (!in || count > D3D12_IA_VERTEX_INPUT_STRUCTURE_ELEMENT_COUNT)
                    break;
                e.elements.resize(count);
                in.read(reinterpret_cast<char*>(e.elements.data()), std::streamsize(count * sizeof(e.elements[0])));
                in.read(reinterpret_cast<char*>(&e.state), sizeof(e.state));
                if (!in || shaders.count(e.vs) == 0 || (e.ps != 0 && shaders.count(e.ps) == 0))
                    break;
                entries.push_back(std::move(e));
            }
            if (!in)
            {
                LOG_GPU(WARN, "D3D12: pipeline manifest is damaged; kept %zu entries", entries.size());
                m_manifest_dirty = true;
            }
            for (const auto& e : entries)
            {
                m_manifest_names.insert(e.name);
                m_manifest_entries.push_back(e);
                m_manifest_shaders[e.vs] = shaders[e.vs];
                if (e.ps != 0)
                    m_manifest_shaders[e.ps] = shaders[e.ps];
            }
            return entries;
        }

        // Called with m_library_mutex held, for each pipeline loaded from or stored in the library.
        void RecordManifest(uint64_t name, const D3D12_GRAPHICS_PIPELINE_STATE_DESC& pd)
        {
            if (!m_manifest_names.insert(name).second)
                return;
            ManifestEntry e;
            e.name = name;
            auto shader = [this](const D3D12_SHADER_BYTECODE& code) {
                const uint64_t hash = XXH3_64bits(code.pShaderBytecode, code.BytecodeLength);
                auto& slot = m_manifest_shaders[hash];
                if (slot == nullptr)
                {
                    const auto* bytes = static_cast<const uint8_t*>(code.pShaderBytecode);
                    slot = std::make_shared<const std::vector<uint8_t>>(bytes, bytes + code.BytecodeLength);
                }
                return hash;
            };
            e.vs = shader(pd.VS);
            e.ps = pd.PS.BytecodeLength != 0 ? shader(pd.PS) : 0;
            for (UINT i = 0; i < pd.InputLayout.NumElements; ++i)
            {
                const auto& el = pd.InputLayout.pInputElementDescs[i];
                e.elements.push_back({el.SemanticIndex, uint32_t(el.Format), el.InputSlot, el.AlignedByteOffset});
            }
            e.state = StateOf(pd);
            m_manifest_entries.push_back(std::move(e));
            m_manifest_dirty = true;
        }

        // Called with m_library_mutex held.
        void SaveManifest()
        {
            if (!m_manifest_dirty || m_cache_dir.empty())
                return;
            const auto path = m_cache_dir / "pipelines.manifest", temp = m_cache_dir / "pipelines.manifest.tmp";
            {
                std::ofstream out(temp, std::ios::binary | std::ios::trunc);
                auto u32 = [&out](uint32_t v) { out.write(reinterpret_cast<const char*>(&v), sizeof(v)); };
                auto u64 = [&out](uint64_t v) { out.write(reinterpret_cast<const char*>(&v), sizeof(v)); };
                u32(kManifestMagic);
                u32(kManifestVersion);
                u32(sizeof(ManifestState));
                u32(uint32_t(m_manifest_shaders.size()));
                for (const auto& [hash, bytes] : m_manifest_shaders)
                {
                    u64(hash);
                    u32(uint32_t(bytes->size()));
                    out.write(reinterpret_cast<const char*>(bytes->data()), std::streamsize(bytes->size()));
                }
                u32(uint32_t(m_manifest_entries.size()));
                for (const auto& e : m_manifest_entries)
                {
                    u64(e.name);
                    u64(e.vs);
                    u64(e.ps);
                    u32(uint32_t(e.elements.size()));
                    out.write(reinterpret_cast<const char*>(e.elements.data()), std::streamsize(e.elements.size() * sizeof(e.elements[0])));
                    out.write(reinterpret_cast<const char*>(&e.state), sizeof(e.state));
                }
                if (!out)
                {
                    LOG_GPU(WARN, "D3D12: pipeline manifest could not be written");
                    return;
                }
            }
            std::error_code ec;
            std::filesystem::rename(temp, path, ec);
            if (ec)
                LOG_GPU(WARN, "D3D12: pipeline manifest could not be replaced (%s)", ec.message().c_str());
            m_manifest_dirty = false;
        }

        // Background prebuild: first the DXIL cache into memory (CompileShader takes from it),
        // then every manifest pipeline from the library into m_prebuilt (CreatePipeline takes
        // from it). The library calls share m_library_mutex with the render thread's.
        void StartPrebuild(std::vector<ManifestEntry> entries, std::vector<ComputeEntry> compute)
        {
            ShaderBlobs compute_blobs;
            {
                std::lock_guard lock(m_library_mutex);
                compute_blobs = m_compute_blobs;
            }
            m_prebuild = std::thread([this, entries = std::move(entries), shaders = m_manifest_shaders, compute = std::move(compute),
                                      compute_blobs = std::move(compute_blobs)]() {
                const auto start = std::chrono::steady_clock::now();
                size_t files = 0;
                std::error_code ec;
                for (std::filesystem::directory_iterator it(m_cache_dir / "shaders", ec), end; !ec && it != end; it.increment(ec))
                {
                    if (m_prebuild_stop)
                        return;
                    if (it->path().extension() != ".dxil")
                        continue;
                    std::ifstream in(it->path(), std::ios::binary);
                    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                    if (bytes.empty())
                        continue;
                    std::lock_guard lock(m_prebuilt_mutex);
                    m_dxil.emplace(it->path().filename().string(), std::move(bytes));
                    ++files;
                }
                const auto read = std::chrono::steady_clock::now();
                uint32_t built = 0, failed = 0;
                for (const auto& e : entries)
                {
                    if (m_prebuild_stop)
                        return;
                    D3D12_INPUT_ELEMENT_DESC elements[D3D12_IA_VERTEX_INPUT_STRUCTURE_ELEMENT_COUNT];
                    for (size_t i = 0; i < e.elements.size(); ++i)
                        elements[i] = {"TEXCOORD", e.elements[i][0], DXGI_FORMAT(e.elements[i][1]), e.elements[i][2], e.elements[i][3],
                                       D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0};
                    const auto& vs = *shaders.at(e.vs);
                    D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
                    pd.Flags = m_pso_flags; // opacity micromaps for ray queries (QueryCapabilities)
                    pd.pRootSignature = m_root_signature.Get();
                    pd.VS = {vs.data(), vs.size()};
                    if (e.ps != 0)
                    {
                        const auto& ps = *shaders.at(e.ps);
                        pd.PS = {ps.data(), ps.size()};
                    }
                    else
                        SetCaptureStreamOutput(pd);
                    pd.BlendState = e.state.blend;
                    pd.SampleMask = e.state.sample_mask;
                    pd.RasterizerState = e.state.rasterizer;
                    pd.DepthStencilState = e.state.depth_stencil;
                    pd.InputLayout = {elements, UINT(e.elements.size())};
                    pd.PrimitiveTopologyType = e.state.topology_type;
                    pd.NumRenderTargets = e.state.render_targets;
                    std::memcpy(pd.RTVFormats, e.state.rtv_formats, sizeof(pd.RTVFormats));
                    pd.DSVFormat = e.state.dsv_format;
                    pd.SampleDesc = e.state.sample;
                    wchar_t name[24];
                    swprintf(name, 24, L"%016llx", static_cast<unsigned long long>(e.name));
                    ComPtr<ID3D12PipelineState> state;
                    HRESULT hr;
                    {
                        std::lock_guard lock(m_library_mutex);
                        hr = m_library->LoadGraphicsPipeline(name, &pd, IID_PPV_ARGS(&state));
                    }
                    if (FAILED(hr))
                    {
                        ++failed;
                        continue;
                    }
                    std::lock_guard lock(m_prebuilt_mutex);
                    m_prebuilt.emplace(e.name, std::move(state));
                    ++built;
                }
                // Compute pipelines (ray tracing, NRD, Photo Mode): their root signature is the
                // bindless compute root or a fixed-binding one made from its stored blob.
                uint32_t built_compute = 0;
                for (const auto& e : compute)
                {
                    if (m_prebuild_stop)
                        return;
                    const auto& root_blob = *compute_blobs.at(e.root);
                    ComPtr<ID3D12RootSignature> root;
                    if (e.bindless != 0)
                    {
                        if (e.root != m_compute_root_hash || m_compute_root == nullptr)
                            continue; // another version's bindless root: never asked for
                        root = m_compute_root;
                    }
                    else
                        root = FixedRoot(e.root, root_blob.data(), root_blob.size());
                    if (root == nullptr)
                    {
                        ++failed;
                        continue;
                    }
                    const auto& cs = *compute_blobs.at(e.cs);
                    D3D12_COMPUTE_PIPELINE_STATE_DESC pd{};
                    pd.Flags = m_pso_flags; // opacity micromaps for ray queries (QueryCapabilities)
                    pd.pRootSignature = root.Get();
                    pd.CS = {cs.data(), cs.size()};
                    wchar_t name[24];
                    swprintf(name, 24, L"c%016llx", static_cast<unsigned long long>(e.name));
                    ComPtr<ID3D12PipelineState> state;
                    HRESULT hr;
                    {
                        std::lock_guard lock(m_library_mutex);
                        hr = m_library->LoadComputePipeline(name, &pd, IID_PPV_ARGS(&state));
                    }
                    if (FAILED(hr))
                    {
                        ++failed;
                        continue;
                    }
                    std::lock_guard lock(m_prebuilt_mutex);
                    m_prebuilt.emplace(e.name, std::move(state));
                    ++built, ++built_compute;
                }
                auto ms = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
                LOG_GPU(INFO, "D3D12: pre-built %u pipelines (%u of them compute) in %.1f ms (%u not loadable) after reading %zu cached shaders in %.1f ms",
                        built, built_compute, ms(read, std::chrono::steady_clock::now()), failed, files, ms(start, read));
            });
        }

        void SaveCaches() override { SavePipelineLibrary(); }

        void SavePipelineLibrary()
        {
            std::lock_guard lock(m_library_mutex);
            SaveManifest();
            SaveComputeManifest();
            if (m_library == nullptr || !m_library_dirty)
                return;
            std::vector<uint8_t> data(m_library->GetSerializedSize());
            if (!Check(m_library->Serialize(data.data(), data.size()), "PipelineLibrary::Serialize"))
                return;
            const auto path = m_cache_dir / "pipelines.d3d12lib", temp = m_cache_dir / "pipelines.d3d12lib.tmp";
            {
                std::ofstream out(temp, std::ios::binary | std::ios::trunc);
                out.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
                if (!out)
                {
                    LOG_GPU(WARN, "D3D12: pipeline cache could not be written");
                    return;
                }
            }
            std::error_code ec;
            std::filesystem::rename(temp, path, ec);
            if (ec)
                LOG_GPU(WARN, "D3D12: pipeline cache could not be replaced (%s)", ec.message().c_str());
            m_library_dirty = false;
            LOG_GPU(INFO, "D3D12: pipeline cache saved (%zu bytes; this run: %u loaded, %u of them pre-built, %u created)", data.size(),
                    m_library_hits, m_prebuilt_hits, m_library_misses);
        }

        static std::string CacheName(const std::string& hlsl, bool pixel, bool sm65)
        {
            char name[48];
            snprintf(name, sizeof(name), "%016llx_%s%s.dxil", static_cast<unsigned long long>(XXH3_64bits(hlsl.data(), hlsl.size())),
                     pixel ? "ps" : "vs", sm65 ? "65" : "");
            return name;
        }

        // Written under a temporary name and renamed, so a reader never sees half a file.
        void WriteCachedShader(const std::string& name, const std::vector<uint8_t>& bytecode)
        {
            const auto path = m_cache_dir / "shaders" / name;
            auto temp = path;
            temp += ".tmp" + std::to_string(GetCurrentThreadId());
            {
                std::ofstream out(temp, std::ios::binary | std::ios::trunc);
                out.write(reinterpret_cast<const char*>(bytecode.data()), std::streamsize(bytecode.size()));
                if (!out)
                    return;
            }
            std::error_code ec;
            std::filesystem::rename(temp, path, ec);
            if (ec)
                std::filesystem::remove(temp, ec);
        }

        // --- Ray tracing (rhi.h) ---

        void InitRayTracing()
        {
            D3D12_FEATURE_DATA_D3D12_OPTIONS5 o5{};
            if (FAILED(CheckFeature(D3D12_FEATURE_D3D12_OPTIONS5, &o5, sizeof(o5))) ||
                o5.RaytracingTier < D3D12_RAYTRACING_TIER_1_1 || FAILED(m_device.As(&m_device5)) || FAILED(m_list.As(&m_list4)))
            {
                LOG_GPU(INFO, "D3D12: no DXR 1.1 (ray tracing tier %d): ray tracing is off", int(o5.RaytracingTier));
                m_device5.Reset();
                m_list4.Reset();
                return;
            }
            D3D12_DESCRIPTOR_RANGE ranges[8]{};
            ranges[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
            ranges[0].NumDescriptors = 1;
            for (UINT i = 0; i < 5; i++)
            {
                ranges[3 + i].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
                ranges[3 + i].NumDescriptors = 1;
                ranges[3 + i].BaseShaderRegister = 1 + i;
            }
            ranges[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
            ranges[1].NumDescriptors = UINT_MAX;
            ranges[1].RegisterSpace = 10;
            ranges[2].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER;
            ranges[2].NumDescriptors = UINT_MAX;
            ranges[2].RegisterSpace = 11;
            D3D12_ROOT_PARAMETER params[kComputeRootParameterCount]{};
            params[kComputeConstants].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
            for (UINT i = 0; i < 3; i++)
            {
                params[kComputeScene + i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
                params[kComputeScene + i].Descriptor.ShaderRegister = i;
            }
            for (UINT i = 0; i < 3; i++)
            {
                params[kComputeOutput + i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                params[kComputeOutput + i].DescriptorTable.NumDescriptorRanges = 1;
                params[kComputeOutput + i].DescriptorTable.pDescriptorRanges = &ranges[i];
            }
            for (UINT i = 0; i < 5; i++)
            {
                params[kComputeOutput1 + i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                params[kComputeOutput1 + i].DescriptorTable.NumDescriptorRanges = 1;
                params[kComputeOutput1 + i].DescriptorTable.pDescriptorRanges = &ranges[3 + i];
            }
            {
                D3D12_HEAP_PROPERTIES heap{};
                heap.Type = D3D12_HEAP_TYPE_DEFAULT;
                D3D12_RESOURCE_DESC rd = BufferDesc(256);
                rd.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
                if (!Check(m_device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_COMMON, nullptr,
                                                             IID_PPV_ARGS(&m_null_uav_buffer)),
                           "CreateCommittedResource (compute u6 placeholder)"))
                {
                    m_device5.Reset();
                    m_list4.Reset();
                    return;
                }
                m_null_uav_buffer->SetName(L"compute u6 placeholder");
            }
            params[kComputeOutputBuffer].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
            params[kComputeOutputBuffer].Descriptor.ShaderRegister = 6;
            for (UINT i = 0; i < 6; i++)
            {
                params[kComputeCacheBuffer0 + i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
                params[kComputeCacheBuffer0 + i].Descriptor.ShaderRegister = 7 + i;
            }
            D3D12_ROOT_SIGNATURE_DESC rs{};
            rs.NumParameters = kComputeRootParameterCount;
            rs.pParameters = params;
            ComPtr<ID3DBlob> blob, errors;
            if (FAILED(D3D12SerializeRootSignature(&rs, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &errors)) ||
                !Check(m_device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&m_compute_root)),
                       "CreateRootSignature (compute)"))
            {
                LOG_GPU(ERROR, "D3D12: compute root signature failed: %s; ray tracing is off",
                        errors != nullptr ? static_cast<const char*>(errors->GetBufferPointer()) : "?");
                m_device5.Reset();
                m_list4.Reset();
                return;
            }
            m_compute_root_hash = XXH3_64bits(blob->GetBufferPointer(), blob->GetBufferSize());
            {
                const auto* bytes = static_cast<const uint8_t*>(blob->GetBufferPointer());
                m_compute_root_blob = std::make_shared<const std::vector<uint8_t>>(bytes, bytes + blob->GetBufferSize());
            }
            LOG_GPU(INFO, "D3D12: DXR ray tracing tier %d.%d available", int(o5.RaytracingTier) / 10, int(o5.RaytracingTier) % 10);
            D3D12_FEATURE_DATA_SHADER_MODEL sm{D3D_SHADER_MODEL_6_5};
            m_ray_query_shaders = SUCCEEDED(CheckFeature(D3D12_FEATURE_SHADER_MODEL, &sm, sizeof(sm))) &&
                                  sm.HighestShaderModel >= D3D_SHADER_MODEL_6_5;
            if (!m_ray_query_shaders)
                LOG_GPU(INFO, "D3D12: no shader model 6.5: the scene's shaders cannot trace rays (no ray-traced reflections)");
        }

        bool RayTracingSupported() const override { return m_device5 != nullptr; }
        bool RasterRayQueries() const override { return m_ray_query_shaders; }

        // Pixel shaders that sample a cube map are compiled for shader model 6.5 where the
        // device traces rays from them (xenos_shader_common.h: their ray-traced reflections
        // need RayQuery); everything else for 6.0.
        bool RayQueryShader(const std::string& hlsl, bool pixel) const
        {
            return pixel && m_ray_query_shaders && (hlsl.find("tfetchCube(s") != std::string::npos || hlsl.find("xenosShadowTap(0,") != std::string::npos);
        }

        void SetRasterRayBindings(const Rhi::RasterRayBindings* bindings) override
        {
            if (!m_ray_query_shaders || !EnsureOpen())
                return;
            m_raster_ray = {};
            if (bindings != nullptr)
            {
                auto* scene = static_cast<D3D12AccelerationStructure*>(bindings->scene);
                if (scene != nullptr && scene->buffer != nullptr)
                    m_raster_ray.scene = scene->buffer->GetGPUVirtualAddress();
                for (int i = 0; i < 2; i++)
                    if (auto* b = static_cast<D3D12Buffer*>(bindings->buffers[i]); b != nullptr)
                    {
                        Use(*b, kShaderResourceState);
                        m_raster_ray.buffers[i] = b->resource->GetGPUVirtualAddress();
                    }
                Upload u;
                if (bindings->constants_size != 0 &&
                    Allocate(bindings->constants_size, D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT, u))
                {
                    memcpy(u.cpu, bindings->constants, bindings->constants_size);
                    m_raster_ray.constants = u.gpu;
                }
            }
            ApplyRasterRayBindings();
        }

        // A root SRV or CBV needs an address: an absent one points at the upload ring, which the
        // shaders never read (they trace only when the draw's constants say so).
        void ApplyRasterRayBindings()
        {
            const D3D12_GPU_VIRTUAL_ADDRESS fallback = m_frames[m_frame_slot].upload_gpu;
            auto or_fallback = [&](D3D12_GPU_VIRTUAL_ADDRESS a) { return a != 0 ? a : fallback; };
            m_list->SetGraphicsRootShaderResourceView(kRootRayScene, or_fallback(m_raster_ray.scene));
            m_list->SetGraphicsRootShaderResourceView(kRootRayBuffer0, or_fallback(m_raster_ray.buffers[0]));
            m_list->SetGraphicsRootShaderResourceView(kRootRayBuffer1, or_fallback(m_raster_ray.buffers[1]));
            m_list->SetGraphicsRootConstantBufferView(kRootRayConstants, or_fallback(m_raster_ray.constants));
        }

        std::unique_ptr<Rhi::Pipeline> CreateStreamOutputPipeline(const Rhi::PipelineDesc& desc)
        {
            auto p = std::make_unique<D3D12Pipeline>();
            p->owner = m_self;
            p->stream_output = true;
            std::vector<D3D12_INPUT_ELEMENT_DESC> elements;
            for (const auto& e : desc.elements)
                elements.push_back({"TEXCOORD", e.semantic_index, ToDxgi(e.format), e.slot, e.offset,
                                    D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0});
            D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
            pd.Flags = m_pso_flags; // opacity micromaps for ray queries (QueryCapabilities)
            pd.pRootSignature = m_root_signature.Get();
            pd.VS = {desc.vertex_shader->data(), desc.vertex_shader->size()};
            SetCaptureStreamOutput(pd);
            pd.BlendState.RenderTarget[0].RenderTargetWriteMask = 0;
            pd.SampleMask = UINT_MAX;
            pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
            pd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
            pd.RasterizerState.DepthClipEnable = TRUE;
            pd.InputLayout = {elements.data(), UINT(elements.size())};
            pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            p->topology = desc.topology == Rhi::Topology::TriangleStrip ? D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP
                                                                        : D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
            pd.SampleDesc.Count = 1;
            // In the pipeline library and its manifest as the draw pipelines are (a manifest
            // entry without a pixel shader is a capture pipeline); the name hashes a tag, the
            // vertex shader and the input layout, the only parts that vary.
            wchar_t library_name[24] = {};
            uint64_t library_hash = 0;
            if (m_library != nullptr)
            {
                XXH3_state_t* state = XXH3_createState();
                XXH3_64bits_reset(state);
                const char tag[] = "stream output";
                XXH3_64bits_update(state, tag, sizeof(tag));
                XXH3_64bits_update(state, &kRootSignatureVersion, sizeof(kRootSignatureVersion));
                XXH3_64bits_update(state, desc.vertex_shader->data(), desc.vertex_shader->size());
                for (const auto& e : elements)
                {
                    const uint32_t fields[4] = {e.SemanticIndex, uint32_t(e.Format), e.InputSlot, e.AlignedByteOffset};
                    XXH3_64bits_update(state, fields, sizeof(fields));
                }
                library_hash = XXH3_64bits_digest(state);
                XXH3_freeState(state);
                swprintf(library_name, 24, L"%016llx", static_cast<unsigned long long>(library_hash));
                {
                    std::lock_guard lock(m_prebuilt_mutex);
                    if (auto it = m_prebuilt.find(library_hash); it != m_prebuilt.end())
                    {
                        p->state = std::move(it->second);
                        m_prebuilt.erase(it);
                        m_library_hits++, m_prebuilt_hits++;
                        return p;
                    }
                }
                std::lock_guard lock(m_library_mutex);
                if (m_manifest_names.count(library_hash) != 0 &&
                    SUCCEEDED(m_library->LoadGraphicsPipeline(library_name, &pd, IID_PPV_ARGS(&p->state))))
                {
                    m_library_hits++;
                    return p;
                }
            }
            if (!Check(m_device->CreateGraphicsPipelineState(&pd, IID_PPV_ARGS(&p->state)), "CreateGraphicsPipelineState (stream output)"))
            {
                DrainDebugMessages();
                return nullptr;
            }
            if (m_library != nullptr)
            {
                std::lock_guard lock(m_library_mutex);
                if (SUCCEEDED(m_library->StorePipeline(library_name, p->state.Get())))
                    m_library_misses++, m_library_dirty = true;
                RecordManifest(library_hash, pd);
            }
            return p;
        }

        // Geometry capture (CreateStreamOutputPipeline): per vertex, the capture variant's
        // position, then TEXCOORD0 as the vertex shader wrote it (Rhi::kCapturedVertexBytes);
        // nothing rasterized.
        static void SetCaptureStreamOutput(D3D12_GRAPHICS_PIPELINE_STATE_DESC& pd)
        {
            static const D3D12_SO_DECLARATION_ENTRY entries[] = {{0, "SV_Position", 0, 0, 4, 0}, {0, "TEXCOORD", 0, 0, 4, 0}};
            static const UINT stride = Rhi::kCapturedVertexBytes;
            pd.StreamOutput.pSODeclaration = entries;
            pd.StreamOutput.NumEntries = UINT(std::size(entries));
            pd.StreamOutput.pBufferStrides = &stride;
            pd.StreamOutput.NumStrides = 1;
            pd.StreamOutput.RasterizedStream = D3D12_SO_NO_RASTERIZED_STREAM;
        }

        std::unique_ptr<Rhi::Buffer> CreateStreamOutputBuffer(uint32_t size, const char* name) override
        {
            if (m_device5 == nullptr)
                return nullptr;
            auto b = std::make_unique<D3D12Buffer>();
            b->owner = m_self;
            b->size = (size + 15) & ~15u;
            b->stream_output = true;
            D3D12_HEAP_PROPERTIES heap{};
            heap.Type = D3D12_HEAP_TYPE_DEFAULT;
            const D3D12_RESOURCE_DESC rd = BufferDesc(uint64_t(b->size) + 16); // + the filled-size counter
            if (!Check(m_device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_COMMON, nullptr,
                                                         IID_PPV_ARGS(&b->resource)),
                       "CreateCommittedResource (stream output)"))
                return nullptr;
            b->resource->SetName(Widen(name).c_str());
            return b;
        }

        void SetStreamOutput(Rhi::Buffer* buffer, bool reset) override
        {
            if (m_device5 == nullptr || !EnsureOpen())
                return;
            auto* b = static_cast<D3D12Buffer*>(buffer);
            if (b == nullptr || !b->stream_output)
            {
                if (m_stream_output != nullptr)
                    m_list->SOSetTargets(0, 0, nullptr);
                m_stream_output = nullptr;
                return;
            }
            if (reset)
            {
                // The counter (u64 at offset size) back to 0: the next draw writes from offset 0.
                Upload u;
                if (!Allocate(16, 16, u))
                    return;
                memset(u.cpu, 0, 16);
                Use(*b, D3D12_RESOURCE_STATE_COPY_DEST);
                m_list->CopyBufferRegion(b->resource.Get(), b->size, u.resource, u.offset, 16);
            }
            Use(*b, D3D12_RESOURCE_STATE_STREAM_OUT);
            const D3D12_GPU_VIRTUAL_ADDRESS base = b->resource->GetGPUVirtualAddress();
            const D3D12_STREAM_OUTPUT_BUFFER_VIEW view{base, b->size, base + b->size};
            m_list->SOSetTargets(0, 1, &view);
            m_stream_output = b;
        }

        std::unique_ptr<Rhi::AccelerationStructure> CreateAccelerationStructure(const char* name) override
        {
            if (m_device5 == nullptr)
                return nullptr;
            auto a = std::make_unique<D3D12AccelerationStructure>();
            a->name = Widen(name);
            a->owner = m_self;
            return a;
        }

        // Grows a default-heap buffer for an acceleration structure or its scratch.
        bool EnsureRayBuffer(ComPtr<ID3D12Resource>& buffer, uint64_t& size, uint64_t needed, D3D12_RESOURCE_STATES state,
                             const std::wstring& name)
        {
            if (buffer != nullptr && size >= needed)
                return true;
            RetireResource(std::move(buffer));
            const uint64_t grown = std::max<uint64_t>(needed + needed / 4, 64 * 1024);
            D3D12_HEAP_PROPERTIES heap{};
            heap.Type = D3D12_HEAP_TYPE_DEFAULT;
            D3D12_RESOURCE_DESC rd = BufferDesc(grown);
            rd.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            if (!Check(m_device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &rd, state, nullptr, IID_PPV_ARGS(&buffer)),
                       "CreateCommittedResource (acceleration structure)"))
            {
                size = 0;
                return false;
            }
            buffer->SetName(name.c_str());
            size = grown;
            return true;
        }

        bool BuildAccelerationStructure(D3D12AccelerationStructure& a, const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS& inputs)
        {
            D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO info{};
            m_device5->GetRaytracingAccelerationStructurePrebuildInfo(&inputs, &info);
            if (info.ResultDataMaxSizeInBytes == 0 ||
                !EnsureRayBuffer(a.buffer, a.buffer_size, info.ResultDataMaxSizeInBytes, D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE,
                                 a.name) ||
                // Buffers start in the common state (D3D12 ignores any other initial state) and
                // are promoted to unordered access by the build.
                !EnsureRayBuffer(a.scratch, a.scratch_size, info.ScratchDataSizeInBytes, D3D12_RESOURCE_STATE_COMMON,
                                 a.name + L" scratch"))
                return false;
            D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC build{};
            build.Inputs = inputs;
            build.DestAccelerationStructureData = a.buffer->GetGPUVirtualAddress();
            build.ScratchAccelerationStructureData = a.scratch->GetGPUVirtualAddress();
            Census("acceleration structure build");
            CheckMarked("acceleration structure build: " + std::string(a.name.begin(), a.name.end()));
            m_list4->BuildRaytracingAccelerationStructure(&build, 0, nullptr);
            // The structure is read by the next build (TLAS) or trace only after this one ends.
            D3D12_RESOURCE_BARRIER b{};
            b.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
            b.UAV.pResource = a.buffer.Get();
            m_list->ResourceBarrier(1, &b);
            return true;
        }

        // The opacity micromap array the alpha-tested geometry links to (DXR 1.2,
        // RenderCaps::omm_on): four micromaps of subdivision level 0 (one micro-triangle, the
        // whole triangle), 4-state, holding transparent, opaque, unknown-transparent and
        // unknown-opaque in that order, so a triangle's micromap index is its state
        // (Rhi::kOpacity*). Level 0 needs no knowledge of the micro-triangle order; each
        // micromap's byte repeats its 2-bit state in all four positions. Built once.
        bool BuildOpacityStates()
        {
            if (m_opacity_built)
                return true;
            if (m_opacity_failed || !EnsureOpen())
                return false;
            m_opacity_failed = true; // until it succeeds
            PIXScopedEvent event(m_list.Get(), "Opacity micromaps (whole-triangle states)");
            constexpr uint32_t kDescsAt = 128; // the micromaps' data at 0, their descriptions here
            uint8_t source[kDescsAt + 4 * sizeof(D3D12_RAYTRACING_OPACITY_MICROMAP_DESC)] = {};
            const uint8_t states[4] = {0x00, 0x55, 0xAA, 0xFF}; // 2-bit 0, 1, 2, 3 repeated
            for (uint32_t i = 0; i < 4; i++)
            {
                source[i * 16] = states[i];
                D3D12_RAYTRACING_OPACITY_MICROMAP_DESC d{};
                d.ByteOffset = i * 16;
                d.SubdivisionLevel = 0;
                d.Format = D3D12_RAYTRACING_OPACITY_MICROMAP_FORMAT_OC1_4_STATE;
                std::memcpy(source + kDescsAt + i * sizeof(d), &d, sizeof(d));
            }
            m_opacity_source = CreateBuffer(sizeof(source), "opacity micromaps: source");
            if (m_opacity_source == nullptr)
                return false;
            UploadBuffer(*m_opacity_source, 0, source, sizeof(source));
            auto& src = static_cast<D3D12Buffer&>(*m_opacity_source);
            Use(src, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            const D3D12_GPU_VIRTUAL_ADDRESS va = src.resource->GetGPUVirtualAddress();
            const D3D12_RAYTRACING_OPACITY_MICROMAP_HISTOGRAM_ENTRY histogram{4, 0, D3D12_RAYTRACING_OPACITY_MICROMAP_FORMAT_OC1_4_STATE};
            D3D12_RAYTRACING_OPACITY_MICROMAP_ARRAY_DESC array{};
            array.NumOmmHistogramEntries = 1;
            array.pOmmHistogram = &histogram;
            array.InputBuffer = va; // 128-byte aligned: a buffer's start
            array.PerOmmDescs = {va + kDescsAt, sizeof(D3D12_RAYTRACING_OPACITY_MICROMAP_DESC)};
            D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs{};
            inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_OPACITY_MICROMAP_ARRAY;
            inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
            inputs.NumDescs = 1;
            inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
            inputs.pOpacityMicromapArrayDesc = &array;
            m_opacity_states.name = L"opacity micromaps (whole-triangle states)";
            if (!BuildAccelerationStructure(m_opacity_states, inputs))
            {
                LOG_GPU(ERROR, "DXR 1.2: the opacity micromap array could not be built; alpha-tested geometry keeps the shader test");
                return false;
            }
            LOG_GPU(INFO, "DXR 1.2: opacity micromap array built (4 whole-triangle states, %llu bytes)",
                    static_cast<unsigned long long>(m_opacity_states.buffer_size));
            m_opacity_built = true;
            m_opacity_failed = false;
            return true;
        }

        bool BuildBottomLevel(Rhi::AccelerationStructure& blas, const std::vector<Rhi::RayGeometry>& geometry, bool fast_build) override
        {
            if (m_device5 == nullptr || geometry.empty() || !EnsureOpen())
                return false;
            const bool any_opacity = std::any_of(geometry.begin(), geometry.end(), [](const Rhi::RayGeometry& g) { return g.opacity != nullptr; });
            // Without the micromap array (its build failed, logged) the triangles stay ordinary.
            const bool use_opacity = any_opacity && BuildOpacityStates();
            PIXScopedEvent event(m_list.Get(), "BLAS build");
            std::vector<D3D12_RAYTRACING_GEOMETRY_DESC> descs;
            // Opacity micromap geometry points at its triangles and linkage (kept here until
            // the build is recorded).
            std::vector<D3D12_RAYTRACING_GEOMETRY_TRIANGLES_DESC> triangles;
            std::vector<D3D12_RAYTRACING_GEOMETRY_OMM_LINKAGE_DESC> links;
            triangles.reserve(geometry.size());
            links.reserve(geometry.size());
            for (const auto& g : geometry)
            {
                auto* b = static_cast<D3D12Buffer*>(g.vertices);
                if (b == nullptr || g.vertex_count < 3)
                    continue;
                Use(*b, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                D3D12_RAYTRACING_GEOMETRY_TRIANGLES_DESC t{};
                t.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
                t.VertexCount = g.vertex_count - g.vertex_count % 3;
                t.VertexBuffer.StartAddress = b->resource->GetGPUVirtualAddress() + g.offset;
                t.VertexBuffer.StrideInBytes = g.stride;
                D3D12_RAYTRACING_GEOMETRY_DESC d{};
                d.Flags = g.opaque ? D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE : D3D12_RAYTRACING_GEOMETRY_FLAG_NONE;
                if (auto* o = static_cast<D3D12Buffer*>(g.opacity); o != nullptr && use_opacity)
                {
                    // One state a triangle (Rhi::kOpacity*), each the index of one of the four
                    // whole-triangle micromaps (BuildOpacityStates); the geometry's opaque flag
                    // no longer applies.
                    Use(*o, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                    triangles.push_back(t);
                    D3D12_RAYTRACING_GEOMETRY_OMM_LINKAGE_DESC link{};
                    link.OpacityMicromapIndexBuffer.StartAddress = o->resource->GetGPUVirtualAddress() + g.opacity_offset;
                    link.OpacityMicromapIndexBuffer.StrideInBytes = 4;
                    link.OpacityMicromapIndexFormat = DXGI_FORMAT_R32_UINT;
                    link.OpacityMicromapBaseLocation = 0;
                    link.OpacityMicromapArray = m_opacity_states.buffer->GetGPUVirtualAddress();
                    links.push_back(link);
                    d.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_OMM_TRIANGLES;
                    d.OmmTriangles.pTriangles = &triangles.back();
                    d.OmmTriangles.pOmmLinkage = &links.back();
                }
                else
                {
                    d.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
                    d.Triangles = t;
                }
                descs.push_back(d);
            }
            if (descs.empty())
                return false;
            D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs{};
            inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
            inputs.Flags = fast_build ? D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_BUILD
                                      : D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
            inputs.NumDescs = UINT(descs.size());
            inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
            inputs.pGeometryDescs = descs.data();
            return BuildAccelerationStructure(static_cast<D3D12AccelerationStructure&>(blas), inputs);
        }

        bool BuildTopLevel(Rhi::AccelerationStructure& tlas, const std::vector<Rhi::RayInstance>& instances) override
        {
            if (m_device5 == nullptr || instances.empty() || !EnsureOpen())
                return false;
            PIXScopedEvent event(m_list.Get(), "TLAS build");
            Upload u;
            const uint32_t bytes = uint32_t(instances.size() * sizeof(D3D12_RAYTRACING_INSTANCE_DESC));
            if (!Allocate(bytes, D3D12_RAYTRACING_INSTANCE_DESCS_BYTE_ALIGNMENT, u))
                return false;
            auto* out = reinterpret_cast<D3D12_RAYTRACING_INSTANCE_DESC*>(u.cpu);
            UINT n = 0;
            for (const auto& i : instances)
            {
                auto* blas = static_cast<D3D12AccelerationStructure*>(i.blas);
                if (blas == nullptr || blas->buffer == nullptr)
                    continue;
                D3D12_RAYTRACING_INSTANCE_DESC d{};
                memcpy(d.Transform, i.transform, sizeof(d.Transform));
                d.InstanceID = i.id & 0xFFFFFF;
                d.InstanceMask = i.mask;
                d.AccelerationStructure = blas->buffer->GetGPUVirtualAddress();
                out[n++] = d;
            }
            if (n == 0)
                return false;
            D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs{};
            inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
            inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
            inputs.NumDescs = n;
            inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
            inputs.InstanceDescs = u.gpu;
            return BuildAccelerationStructure(static_cast<D3D12AccelerationStructure&>(tlas), inputs);
        }

        std::unique_ptr<Rhi::ComputePipeline> CreateComputePipeline(const std::string& hlsl, const char* name, std::string& error) override
        {
            const auto t0 = std::chrono::steady_clock::now();
            auto p = MakeComputePipeline(hlsl, name, error);
            m_compute_work_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            m_compute_work_count++;
            return p;
        }

        // Shader model 6.10 with the LinAlg matrix API (Rhi::Device::CreateLinAlgComputePipeline):
        // compiled whatever the GPU, so the compiler path is proven and logged; a pipeline only
        // where the GPU reports SM 6.10 and a LinAlg tier (RenderCaps::Neural).
        std::unique_ptr<Rhi::ComputePipeline> CreateLinAlgComputePipeline(const std::string& hlsl, const char* name, std::string& error,
                                                                           size_t* dxil_bytes) override
        {
            if (dxil_bytes != nullptr)
                *dxil_bytes = 0;
            std::vector<uint8_t> bytecode;
            if (!Rhi::CompileD3D12ShaderProfile(hlsl, L"cs_6_10", bytecode, error))
                return nullptr;
            if (dxil_bytes != nullptr)
                *dxil_bytes = bytecode.size();
            if (!m_caps.Neural())
            {
                error = "the GPU or driver reports no SM 6.10 LinAlg tier";
                return nullptr;
            }
            const auto t0 = std::chrono::steady_clock::now();
            auto p = MakeComputePipeline(hlsl, name, error, L"cs_6_10", "cs610");
            m_compute_work_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            m_compute_work_count++;
            return p;
        }

        std::unique_ptr<Rhi::ComputePipeline> MakeComputePipeline(const std::string& hlsl, const char* name, std::string& error,
                                                                   const wchar_t* profile = L"cs_6_5", const char* tag = "cs65")
        {
            if (m_compute_root == nullptr)
            {
                error = "no ray tracing on this device";
                return nullptr;
            }
            // DXIL from the disk cache (read ahead by the prebuild) when there, as CompileShader.
            std::vector<uint8_t> bytecode;
            char file[48];
            snprintf(file, sizeof(file), "%016llx_%s.dxil", static_cast<unsigned long long>(XXH3_64bits(hlsl.data(), hlsl.size())), tag);
            if (!m_cache_dir.empty())
            {
                std::lock_guard lock(m_prebuilt_mutex);
                if (auto it = m_dxil.find(file); it != m_dxil.end())
                {
                    bytecode = std::move(it->second);
                    m_dxil.erase(it);
                }
            }
            if (bytecode.empty() && !m_cache_dir.empty())
                if (std::ifstream in(m_cache_dir / "shaders" / file, std::ios::binary); in)
                    bytecode.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
            if (bytecode.empty())
            {
                if (!Rhi::CompileD3D12ShaderProfile(hlsl, profile, bytecode, error))
                    return nullptr;
                if (!m_cache_dir.empty())
                    WriteCachedShader(file, bytecode);
            }
            auto p = std::make_unique<D3D12ComputePipeline>();
            p->owner = m_self;
            p->name = name != nullptr ? name : "";
            p->state = ComputeState(m_compute_root.Get(), m_compute_root_hash, m_compute_root_blob, bytecode.data(), bytecode.size());
            if (p->state == nullptr)
            {
                error = "CreateComputePipelineState failed";
                return nullptr;
            }
            p->state->SetName(Widen(name).c_str());
            return p;
        }

        // The compute root signature and a dispatch's bindings (Rhi::ComputeBindings), for
        // Dispatch and DispatchRays (a ray generation shader reads the same registers).
        bool BindCompute(const Rhi::ComputeBindings& bindings)
        {
            if (m_compute_root == nullptr || !EnsureOpen())
                return false;
            // No render targets in a dispatch: textures the last draws rendered to can be read
            // (TransitionPending leaves bound targets alone); the next draw binds its own.
            m_current_rt = m_current_rt2 = m_current_depth = nullptr;
            TransitionPending();
            m_list->SetComputeRootSignature(m_compute_root.Get());
            if (bindings.constants_size != 0)
            {
                Upload u;
                if (!Allocate(bindings.constants_size, D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT, u))
                    return false;
                memcpy(u.cpu, bindings.constants, bindings.constants_size);
                m_list->SetComputeRootConstantBufferView(kComputeConstants, u.gpu);
            }
            else
                m_list->SetComputeRootConstantBufferView(kComputeConstants, m_frames[m_frame_slot].upload_gpu);
            auto* scene = static_cast<D3D12AccelerationStructure*>(bindings.scene);
            // A root SRV needs an address: an absent scene or buffer reads the upload ring (never traced / read
            // by a shader that checks its constants first).
            const D3D12_GPU_VIRTUAL_ADDRESS fallback = m_frames[m_frame_slot].upload_gpu;
            m_list->SetComputeRootShaderResourceView(kComputeScene, scene != nullptr && scene->buffer != nullptr
                                                                         ? scene->buffer->GetGPUVirtualAddress()
                                                                         : fallback);
            for (UINT i = 0; i < 2; i++)
            {
                auto* b = static_cast<D3D12Buffer*>(bindings.buffers[i]);
                if (b != nullptr)
                    Use(*b, kShaderResourceState); // also readable by the raster ray bindings' pixel shaders
                m_list->SetComputeRootShaderResourceView(kComputeBuffer0 + i, b != nullptr ? b->resource->GetGPUVirtualAddress() : fallback);
            }
            const D3D12_GPU_DESCRIPTOR_HANDLE heap = m_srv_heap->GetGPUDescriptorHandleForHeapStart();
            // An absent output binds the heap's first slot (never written by a shader that is
            // not given one).
            const UINT slots[6] = {kComputeOutput, kComputeOutput1, kComputeOutput2, kComputeOutput3, kComputeOutput4, kComputeOutput5};
            Rhi::Texture* outputs[6] = {bindings.output, bindings.more_outputs[0], bindings.more_outputs[1], bindings.more_outputs[2],
                                        bindings.more_outputs[3], bindings.more_outputs[4]};
            for (UINT i = 0; i < 6; i++)
            {
                auto* out = static_cast<D3D12Texture*>(outputs[i]);
                if (out == nullptr)
                {
                    m_list->SetComputeRootDescriptorTable(slots[i], heap);
                    continue;
                }
                if (out->uav < 0)
                {
                    if (m_srv_next >= kBindlessViewLimit && m_free_srv.empty())
                    {
                        LOG_GPU(ERROR, "D3D12: out of descriptor slots for a compute output");
                        return false;
                    }
                    out->uav = TakeFree(m_free_srv, m_srv_next);
                    m_device->CreateUnorderedAccessView(out->resource.Get(), nullptr, nullptr, CpuHandle(m_srv_heap.Get(), m_srv_size, uint32_t(out->uav)));
                }
                Use(*out, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                m_list->SetComputeRootDescriptorTable(slots[i], {heap.ptr + uint64_t(out->uav) * m_srv_size});
            }
            // A root UAV needs an address: without a buffer output, a small buffer of its own
            // (never written by a shader that is not given one).
            if (auto* ob = static_cast<D3D12Buffer*>(bindings.output_buffer); ob != nullptr)
            {
                Use(*ob, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                m_list->SetComputeRootUnorderedAccessView(kComputeOutputBuffer, ob->resource->GetGPUVirtualAddress());
            }
            else
                m_list->SetComputeRootUnorderedAccessView(kComputeOutputBuffer, m_null_uav_buffer->GetGPUVirtualAddress());
            // A radiance cache's buffers: the dispatch waits for every earlier write (the
            // cache's own calls and the passes before that wrote them).
            bool cache = false;
            for (UINT i = 0; i < 6; i++)
            {
                auto* cb = static_cast<D3D12Buffer*>(bindings.cache_buffers[i]);
                cache = cache || cb != nullptr;
                m_list->SetComputeRootUnorderedAccessView(kComputeCacheBuffer0 + i, cb != nullptr ? cb->resource->GetGPUVirtualAddress()
                                                                                                 : m_null_uav_buffer->GetGPUVirtualAddress());
            }
            if (cache)
                UavBarrierAll();
            m_list->SetComputeRootDescriptorTable(kComputeTextures, heap);
            m_list->SetComputeRootDescriptorTable(kComputeSamplers, m_sampler_heap->GetGPUDescriptorHandleForHeapStart());
            return true;
        }

        void Dispatch(Rhi::ComputePipeline& pipeline, const Rhi::ComputeBindings& bindings, uint32_t x, uint32_t y, uint32_t z) override
        {
            Census("compute dispatch");
            if (!BindCompute(bindings))
                return;
            CheckMarked(static_cast<D3D12ComputePipeline&>(pipeline).name);
            m_list->SetPipelineState(static_cast<D3D12ComputePipeline&>(pipeline).state.Get());
            m_list->Dispatch(x, y, z);
            m_current_pipeline = nullptr; // the next draw sets its graphics pipeline again
            m_bound = {};
        }

        // A ray generation pipeline (CreateRayGenPipeline): a DXR state object of the one shader,
        // with the compute root signature as its global root signature, and its shader table (the
        // one ray generation record; no hit groups or miss shaders, as it traces only inline).
        class D3D12RayGenPipeline final : public Rhi::ComputePipeline
        {
        public:
            ComPtr<ID3D12StateObject> state;
            ComPtr<ID3D12Resource> table;
            std::string name; // for the debug-marker check (CheckMarked)
        };

        std::unique_ptr<Rhi::ComputePipeline> CreateRayGenPipeline(const std::string& hlsl, const char* name, std::string& error) override
        {
            if (m_compute_root == nullptr || m_device5 == nullptr)
            {
                error = "no ray tracing on this device";
                return nullptr;
            }
            const auto t0 = std::chrono::steady_clock::now();
            // DXIL from the disk cache when there (keyed by the source, as compute shaders).
            std::vector<uint8_t> bytecode;
            char file[48];
            snprintf(file, sizeof(file), "%016llx_lib69.dxil", static_cast<unsigned long long>(XXH3_64bits(hlsl.data(), hlsl.size())));
            if (!m_cache_dir.empty())
                if (std::ifstream in(m_cache_dir / "shaders" / file, std::ios::binary); in)
                    bytecode.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
            if (bytecode.empty())
            {
                if (!Rhi::CompileD3D12ShaderProfile(hlsl, L"lib_6_9", bytecode, error))
                    return nullptr;
                if (!m_cache_dir.empty())
                    WriteCachedShader(file, bytecode);
            }
            static const wchar_t kExport[] = L"main";
            D3D12_EXPORT_DESC export_desc{kExport, nullptr, D3D12_EXPORT_FLAG_NONE};
            D3D12_DXIL_LIBRARY_DESC library{};
            library.DXILLibrary = {bytecode.data(), bytecode.size()};
            library.NumExports = 1;
            library.pExports = &export_desc;
            D3D12_GLOBAL_ROOT_SIGNATURE global{m_compute_root.Get()};
            D3D12_RAYTRACING_SHADER_CONFIG shader_config{4, 8}; // no TraceRay: the smallest payload and attributes
            D3D12_RAYTRACING_PIPELINE_CONFIG pipeline_config{1};
            D3D12_STATE_SUBOBJECT subobjects[] = {
                {D3D12_STATE_SUBOBJECT_TYPE_DXIL_LIBRARY, &library},
                {D3D12_STATE_SUBOBJECT_TYPE_GLOBAL_ROOT_SIGNATURE, &global},
                {D3D12_STATE_SUBOBJECT_TYPE_RAYTRACING_SHADER_CONFIG, &shader_config},
                {D3D12_STATE_SUBOBJECT_TYPE_RAYTRACING_PIPELINE_CONFIG, &pipeline_config},
            };
            D3D12_STATE_OBJECT_DESC desc{D3D12_STATE_OBJECT_TYPE_RAYTRACING_PIPELINE, UINT(std::size(subobjects)), subobjects};
            auto p = std::make_unique<D3D12RayGenPipeline>();
            p->name = name != nullptr ? name : "";
            if (FAILED(m_device5->CreateStateObject(&desc, IID_PPV_ARGS(&p->state))))
            {
                error = "CreateStateObject failed";
                return nullptr;
            }
            p->state->SetName(Widen(name).c_str());
            ComPtr<ID3D12StateObjectProperties> properties;
            const void* identifier = nullptr;
            if (SUCCEEDED(p->state.As(&properties)))
                identifier = properties->GetShaderIdentifier(kExport);
            if (identifier == nullptr)
            {
                error = "no shader identifier for main";
                return nullptr;
            }
            // The shader table: one record (the identifier), in an upload heap (written once).
            D3D12_HEAP_PROPERTIES heap{};
            heap.Type = D3D12_HEAP_TYPE_UPLOAD;
            const D3D12_RESOURCE_DESC rd = BufferDesc(D3D12_RAYTRACING_SHADER_TABLE_BYTE_ALIGNMENT);
            void* mapped = nullptr;
            if (!Check(m_device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                         IID_PPV_ARGS(&p->table)),
                       "CreateCommittedResource (shader table)") ||
                FAILED(p->table->Map(0, nullptr, &mapped)))
            {
                error = "shader table";
                return nullptr;
            }
            std::memcpy(mapped, identifier, D3D12_SHADER_IDENTIFIER_SIZE_IN_BYTES);
            p->table->Unmap(0, nullptr);
            m_compute_work_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            m_compute_work_count++;
            return p;
        }

        void DispatchRays(Rhi::ComputePipeline& pipeline, const Rhi::ComputeBindings& bindings, uint32_t width, uint32_t height) override
        {
            Census("ray dispatch");
            auto& p = static_cast<D3D12RayGenPipeline&>(pipeline);
            if (m_list4 == nullptr || !BindCompute(bindings))
                return;
            m_list4->SetPipelineState1(p.state.Get());
            D3D12_DISPATCH_RAYS_DESC d{};
            d.RayGenerationShaderRecord = {p.table->GetGPUVirtualAddress(), D3D12_SHADER_IDENTIFIER_SIZE_IN_BYTES};
            d.Width = width;
            d.Height = height;
            d.Depth = 1;
            CheckMarked(p.name);
            m_list4->DispatchRays(&d);
            m_current_pipeline = nullptr; // the next draw sets its graphics pipeline again
            m_bound = {};
        }

        std::unique_ptr<Rhi::ComputePipeline> CreateFixedComputePipeline(const Rhi::FixedComputeDesc& desc, std::string& error) override
        {
            const auto t0 = std::chrono::steady_clock::now();
            auto p = MakeFixedComputePipeline(desc, error);
            m_compute_work_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            m_compute_work_count++;
            return p;
        }

        std::unique_ptr<Rhi::ComputePipeline> MakeFixedComputePipeline(const Rhi::FixedComputeDesc& desc, std::string& error)
        {
            if (desc.dxil == nullptr || desc.dxil_size == 0 || desc.sampler_count > 4 ||
                desc.textures + desc.storage_textures > kFixedViewCount)
            {
                error = "unsupported fixed-binding pipeline";
                return nullptr;
            }
            D3D12_DESCRIPTOR_RANGE ranges[2]{};
            UINT range_count = 0;
            if (desc.textures != 0)
            {
                D3D12_DESCRIPTOR_RANGE& r = ranges[range_count++];
                r.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
                r.NumDescriptors = desc.textures;
                r.BaseShaderRegister = desc.resources_register;
                r.RegisterSpace = desc.resources_space;
                r.OffsetInDescriptorsFromTableStart = 0;
            }
            if (desc.storage_textures != 0)
            {
                D3D12_DESCRIPTOR_RANGE& r = ranges[range_count++];
                r.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
                r.NumDescriptors = desc.storage_textures;
                r.BaseShaderRegister = desc.resources_register;
                r.RegisterSpace = desc.resources_space;
                r.OffsetInDescriptorsFromTableStart = desc.textures;
            }
            D3D12_ROOT_PARAMETER params[2]{};
            params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
            params[0].Descriptor.ShaderRegister = desc.constants_register;
            params[0].Descriptor.RegisterSpace = desc.constants_space;
            params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            params[1].DescriptorTable.NumDescriptorRanges = range_count;
            params[1].DescriptorTable.pDescriptorRanges = ranges;
            D3D12_STATIC_SAMPLER_DESC samplers[4]{};
            for (uint32_t i = 0; i < desc.sampler_count; i++)
            {
                D3D12_STATIC_SAMPLER_DESC& s = samplers[i];
                s.Filter = desc.sampler_linear[i] ? D3D12_FILTER_MIN_MAG_MIP_LINEAR : D3D12_FILTER_MIN_MAG_MIP_POINT;
                s.AddressU = s.AddressV = s.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
                s.MaxLOD = D3D12_FLOAT32_MAX;
                s.ShaderRegister = desc.samplers_register + i;
                s.RegisterSpace = desc.samplers_space;
            }
            D3D12_ROOT_SIGNATURE_DESC rs{};
            rs.NumParameters = range_count != 0 ? 2 : 1;
            rs.pParameters = params;
            rs.NumStaticSamplers = desc.sampler_count;
            rs.pStaticSamplers = samplers;
            auto p = std::make_unique<D3D12ComputePipeline>();
            p->owner = m_self;
            p->name = desc.name != nullptr ? desc.name : "";
            ComPtr<ID3DBlob> blob, errors;
            if (FAILED(D3D12SerializeRootSignature(&rs, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &errors)))
            {
                error = errors != nullptr ? static_cast<const char*>(errors->GetBufferPointer()) : "D3D12SerializeRootSignature failed";
                return nullptr;
            }
            const uint64_t root_hash = XXH3_64bits(blob->GetBufferPointer(), blob->GetBufferSize());
            p->root = FixedRoot(root_hash, blob->GetBufferPointer(), blob->GetBufferSize());
            if (p->root == nullptr)
            {
                error = "CreateRootSignature (fixed compute) failed";
                return nullptr;
            }
            const auto* root_bytes = static_cast<const uint8_t*>(blob->GetBufferPointer());
            p->state = ComputeState(p->root.Get(), root_hash,
                                    std::make_shared<const std::vector<uint8_t>>(root_bytes, root_bytes + blob->GetBufferSize()),
                                    desc.dxil, desc.dxil_size);
            if (p->state == nullptr)
            {
                error = "CreateComputePipelineState failed";
                return nullptr;
            }
            p->state->SetName(Widen(desc.name).c_str());
            p->textures = desc.textures;
            p->storage_textures = desc.storage_textures;
            return p;
        }

        void DispatchFixed(Rhi::ComputePipeline& pipeline, const Rhi::FixedComputeBindings& bindings, uint32_t x, uint32_t y,
                           uint32_t z) override
        {
            Census("compute dispatch");
            auto& p = static_cast<D3D12ComputePipeline&>(pipeline);
            if (p.root == nullptr || !EnsureOpen())
                return;
            const uint32_t count = p.textures + p.storage_textures;
            if (bindings.texture_count != p.textures || bindings.storage_count != p.storage_textures)
            {
                LOG_GPU(ERROR, "D3D12: a fixed-binding dispatch got %u textures and %u storage textures for %u and %u",
                        bindings.texture_count, bindings.storage_count, p.textures, p.storage_textures);
                return;
            }
            if (m_fixed_views_used + count > kFixedViewCount)
            {
                if (!m_fixed_views_full)
                    LOG_GPU(ERROR, "D3D12: more than %u views for fixed-binding dispatches in a frame; the rest are skipped",
                            kFixedViewCount);
                m_fixed_views_full = true;
                return;
            }
            m_current_rt = m_current_rt2 = m_current_depth = nullptr;
            TransitionPending();
            const uint32_t first = kFixedViewBase + m_frame_slot * kFixedViewCount + m_fixed_views_used;
            for (uint32_t i = 0; i < count; i++)
            {
                const bool storage = i >= p.textures;
                auto* t = static_cast<D3D12Texture*>(storage ? bindings.storage[i - p.textures] : bindings.textures[i]);
                if (t == nullptr || t->kind != Rhi::TextureKind::Texture2D)
                {
                    LOG_GPU(ERROR, "D3D12: a fixed-binding dispatch's resource %u is missing", i);
                    return;
                }
            }
            for (uint32_t i = 0; i < count; i++)
            {
                const bool storage = i >= p.textures;
                auto* t = static_cast<D3D12Texture*>(storage ? bindings.storage[i - p.textures] : bindings.textures[i]);
                const D3D12_CPU_DESCRIPTOR_HANDLE h = CpuHandle(m_srv_heap.Get(), m_srv_size, first + i);
                if (storage)
                {
                    Use(*t, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                    m_device->CreateUnorderedAccessView(t->resource.Get(), nullptr, nullptr, h);
                }
                else
                {
                    Use(*t, kShaderResourceState);
                    m_device->CreateShaderResourceView(t->resource.Get(), nullptr, h);
                }
            }
            m_fixed_views_used += count;
            // The dispatches before may have written what this one reads or writes.
            D3D12_RESOURCE_BARRIER uav{};
            uav.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
            m_list->ResourceBarrier(1, &uav);
            m_list->SetComputeRootSignature(p.root.Get());
            if (bindings.constants_size != 0)
            {
                Upload u;
                if (!Allocate(bindings.constants_size, D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT, u))
                    return;
                memcpy(u.cpu, bindings.constants, bindings.constants_size);
                m_list->SetComputeRootConstantBufferView(0, u.gpu);
            }
            else
                m_list->SetComputeRootConstantBufferView(0, m_frames[m_frame_slot].upload_gpu);
            if (count != 0)
                m_list->SetComputeRootDescriptorTable(1, {m_srv_heap->GetGPUDescriptorHandleForHeapStart().ptr + uint64_t(first) * m_srv_size});
            CheckMarked(p.name);
            m_list->SetPipelineState(p.state.Get());
            m_list->Dispatch(x, y, z);
            m_current_pipeline = nullptr; // the next draw sets its graphics pipeline again
            m_bound = {};
            // As BindRootState: no bindings of this pipeline's views stay for later draws to check.
            m_list->SetComputeRootSignature(m_compute_root != nullptr ? m_compute_root.Get() : m_root_signature.Get());
        }

        void SetGammaRamp(const uint32_t* entries) override
        {
            std::memset(m_ramp, 0, sizeof(m_ramp));
            if (entries == nullptr)
                return;
            m_ramp[0] = 1; // g_RampSet.x
            std::memcpy(m_ramp + 4, entries, 256 * sizeof(uint32_t));
        }

        void SetColorMatrix(const float* matrix) override
        {
            std::memset(m_color, 0, sizeof(m_color));
            if (matrix == nullptr)
                return;
            for (int r = 0; r < 3; r++)
                for (int c = 0; c < 3; c++)
                    m_color[r * 4 + c] = matrix[r * 3 + c];
            m_color[3] = 1.0f;
        }

        bool PrecompileShader(const std::string& hlsl, bool pixel, std::string& error) override
        {
            error.clear();
            if (m_cache_dir.empty())
                return false;
            const bool sm65 = RayQueryShader(hlsl, pixel);
            const std::string name = CacheName(hlsl, pixel, sm65);
            {
                std::lock_guard lock(m_prebuilt_mutex);
                if (m_dxil.count(name) != 0)
                    return false;
            }
            std::error_code ec;
            if (std::filesystem::exists(m_cache_dir / "shaders" / name, ec))
                return false;
            std::vector<uint8_t> bytecode;
            if (!Rhi::CompileD3D12Shader(hlsl, pixel, bytecode, error, sm65))
                return false;
            WriteCachedShader(name, bytecode);
            return true;
        }

        bool CompileShader(const std::string& hlsl, bool pixel, std::vector<uint8_t>& bytecode, std::string& error) override
        {
            const bool sm65 = RayQueryShader(hlsl, pixel);
            if (m_cache_dir.empty())
                return Rhi::CompileD3D12Shader(hlsl, pixel, bytecode, error, sm65);
            const std::string name = CacheName(hlsl, pixel, sm65);
            const auto path = m_cache_dir / "shaders" / name;
            {
                std::lock_guard lock(m_prebuilt_mutex);
                if (auto it = m_dxil.find(name); it != m_dxil.end())
                {
                    bytecode = std::move(it->second);
                    m_dxil.erase(it);
                    return true;
                }
            }
            if (std::ifstream in(path, std::ios::binary); in)
            {
                bytecode.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
                if (!bytecode.empty())
                    return true;
            }
            if (!Rhi::CompileD3D12Shader(hlsl, pixel, bytecode, error, sm65))
                return false;
            WriteCachedShader(name, bytecode);
            return true;
        }

        std::unique_ptr<Rhi::Texture> CreateTexture(const Rhi::TextureDesc& desc) override
        {
            auto t = std::make_unique<D3D12Texture>();
            t->width = desc.width;
            t->height = desc.height;
            t->format = desc.format;
            t->kind = desc.kind;
            D3D12_RESOURCE_DESC rd{};
            rd.Dimension = desc.kind == Rhi::TextureKind::Texture3D ? D3D12_RESOURCE_DIMENSION_TEXTURE3D : D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            rd.Width = desc.width;
            rd.Height = desc.height;
            rd.DepthOrArraySize = UINT16(desc.kind == Rhi::TextureKind::Cube ? 6 : desc.kind == Rhi::TextureKind::Texture3D ? desc.depth : 1);
            rd.MipLevels = UINT16(desc.mips);
            rd.Format = ToDxgi(desc.format);
            rd.SampleDesc.Count = 1;
            rd.Flags = desc.render_target ? D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET : D3D12_RESOURCE_FLAG_NONE;
            if (desc.unordered_access)
                rd.Flags |= D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            if (desc.depth_stencil)
            {
                // Typeless so the depth plane can also be sampled (TextureIndex), e.g. to pack it
                // for a depth resolve.
                rd.Format = DXGI_FORMAT_R32G8X24_TYPELESS;
                rd.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
            }
            D3D12_HEAP_PROPERTIES heap{};
            heap.Type = D3D12_HEAP_TYPE_DEFAULT;
            // Optimized clear values (the debug layer warns about clears without one): the
            // descriptor's colour (transparent black unless set), depth 1 and stencil 0.
            D3D12_CLEAR_VALUE clear{};
            const bool has_clear = desc.render_target || desc.depth_stencil;
            if (desc.depth_stencil)
            {
                clear.Format = DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
                clear.DepthStencil = {1.0f, 0};
            }
            else
            {
                clear.Format = rd.Format;
                std::copy(std::begin(desc.clear_color), std::end(desc.clear_color), std::begin(clear.Color));
            }
            if (rd.Format == DXGI_FORMAT_UNKNOWN ||
                !Check(m_device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_COMMON,
                                                         has_clear ? &clear : nullptr, IID_PPV_ARGS(&t->resource)),
                       "CreateCommittedResource (texture)"))
                return nullptr;
            t->resource->SetName(Widen(desc.name).c_str());

            t->owner = m_self;
            if (desc.depth_stencil)
            {
                if (m_dsv_next >= kDepthStencilViewCount && m_free_dsv.empty())
                {
                    LOG_GPU(ERROR, "D3D12: out of depth-stencil views");
                    return nullptr;
                }
                t->dsv = TakeFree(m_free_dsv, m_dsv_next);
                D3D12_DEPTH_STENCIL_VIEW_DESC dv{};
                dv.Format = ToDxgi(desc.format);
                dv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
                m_device->CreateDepthStencilView(t->resource.Get(), &dv, Dsv(uint32_t(t->dsv)));
            }
            if (desc.render_target)
            {
                if (m_rtv_next >= kRenderTargetViewCount && m_free_rtv.empty())
                {
                    LOG_GPU(ERROR, "D3D12: out of render target views");
                    return nullptr;
                }
                t->rtv = TakeFree(m_free_rtv, m_rtv_next);
                m_device->CreateRenderTargetView(t->resource.Get(), nullptr, Rtv(uint32_t(t->rtv)));
            }
            return t;
        }

        void UploadTexture(Rhi::Texture& texture, const void* data, uint32_t row_pitch, uint32_t slice, uint32_t mip) override
        {
            Census("upload");
            auto& t = static_cast<D3D12Texture&>(texture);
            if (!EnsureOpen())
                return;
            // A 3D texture is one subresource: copy one depth slice into it at z = slice. A cube
            // face is its own subresource (array slice).
            const bool volume = t.kind == Rhi::TextureKind::Texture3D;
            D3D12_RESOURCE_DESC rd = t.resource->GetDesc();
            if (volume)
                rd.DepthOrArraySize = 1;
            else if (slice >= rd.DepthOrArraySize || mip >= rd.MipLevels)
                return;
            D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
            UINT rows = 0;
            UINT64 row_bytes = 0, total = 0;
            const UINT subresource = volume ? 0 : slice * rd.MipLevels + mip;
            m_device->GetCopyableFootprints(&rd, subresource, 1, 0, &footprint, &rows, &row_bytes, &total);
            Upload u;
            if (!Allocate(total, D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT, u))
                return;
            for (UINT y = 0; y < rows; y++)
                memcpy(u.cpu + size_t(y) * footprint.Footprint.RowPitch, static_cast<const uint8_t*>(data) + size_t(y) * row_pitch,
                       size_t(std::min<UINT64>(row_bytes, row_pitch)));
            footprint.Offset = u.offset;
            Use(t, D3D12_RESOURCE_STATE_COPY_DEST);
            D3D12_TEXTURE_COPY_LOCATION dst{}, src{};
            dst.pResource = t.resource.Get();
            dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            dst.SubresourceIndex = subresource;
            src.pResource = u.resource;
            src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            src.PlacedFootprint = footprint;
            m_list->CopyTextureRegion(&dst, 0, 0, volume ? slice : 0, &src, nullptr);
        }

        uint32_t TextureIndex(Rhi::Texture& texture, const Rhi::Swizzle& swizzle) override
        {
            auto& t = static_cast<D3D12Texture&>(texture);
            if (std::find(m_pending_srv.begin(), m_pending_srv.end(), &t) == m_pending_srv.end())
                m_pending_srv.push_back(&t);
            for (const auto& [s, index] : t.views)
                if (s == swizzle)
                    return index;
            if (m_srv_next >= kBindlessViewLimit && m_free_srv.empty())
            {
                LOG_GPU(ERROR, "D3D12: out of bindless texture views");
                return 0;
            }
            const uint32_t index = uint32_t(TakeFree(m_free_srv, m_srv_next));
            D3D12_SHADER_RESOURCE_VIEW_DESC vd{};
            // A depth-stencil texture is sampled through its depth plane.
            vd.Format = t.format == Rhi::Format::D32_FLOAT_S8 ? DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS : ToDxgi(t.format);
            vd.Shader4ComponentMapping = ToComponentMapping(swizzle);
            switch (t.kind)
            {
            case Rhi::TextureKind::Texture2D:
                vd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                vd.Texture2D.MipLevels = UINT(-1);
                break;
            case Rhi::TextureKind::Texture3D:
                vd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
                vd.Texture3D.MipLevels = 1;
                break;
            case Rhi::TextureKind::Cube:
                vd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
                vd.TextureCube.MipLevels = UINT(-1);
                break;
            }
            m_device->CreateShaderResourceView(t.resource.Get(), &vd, CpuHandle(m_srv_heap.Get(), m_srv_size, index));
            t.views.emplace_back(swizzle, index);
            return index;
        }

        uint32_t SamplerIndex(const Rhi::SamplerDesc& desc) override
        {
            for (const auto& [d, index] : m_samplers)
                if (d == desc)
                    return index;
            if (m_samplers.size() >= kSamplerCount)
            {
                LOG_GPU(ERROR, "D3D12: out of samplers");
                return 0;
            }
            const uint32_t index = uint32_t(m_samplers.size());
            D3D12_SAMPLER_DESC sd{};
            const auto type = [](Rhi::Filter f) { return f == Rhi::Filter::Linear ? D3D12_FILTER_TYPE_LINEAR : D3D12_FILTER_TYPE_POINT; };
            sd.Filter = D3D12_ENCODE_BASIC_FILTER(type(desc.min), type(desc.mag), type(desc.mip), D3D12_FILTER_REDUCTION_TYPE_STANDARD);
            sd.AddressU = ToD3D(desc.u);
            sd.AddressV = ToD3D(desc.v);
            sd.AddressW = ToD3D(desc.w);
            sd.MaxLOD = D3D12_FLOAT32_MAX;
            sd.MipLODBias = desc.mip_bias;
            sd.MaxAnisotropy = desc.anisotropy;
            if (desc.anisotropy > 1)
                sd.Filter = D3D12_FILTER_ANISOTROPIC;
            m_device->CreateSampler(&sd, CpuHandle(m_sampler_heap.Get(), m_sampler_size, index));
            m_samplers.emplace_back(desc, index);
            return index;
        }

        std::unique_ptr<Rhi::Buffer> CreateBuffer(uint32_t size, const char* name) override
        {
            auto b = std::make_unique<D3D12Buffer>();
            b->owner = m_self;
            b->size = size;
            D3D12_HEAP_PROPERTIES heap{};
            heap.Type = D3D12_HEAP_TYPE_DEFAULT;
            D3D12_RESOURCE_DESC rd = BufferDesc(std::max<uint32_t>(size, 4));
            rd.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS; // a compute dispatch's output_buffer (u6)
            if (!Check(m_device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_COMMON, nullptr,
                                                         IID_PPV_ARGS(&b->resource)),
                       "CreateCommittedResource (buffer)"))
                return nullptr;
            b->resource->SetName(Widen(name).c_str());
            return b;
        }

        // Placed in shared 32 MB heaps, in sizes of 64 KB (D3D12's placement alignment) times a
        // power of two, and kept for reuse once the GPU is done with them. A resource of its own
        // for each took 0.16 ms to make and 0.08 ms to release: a camera cut that made 2,000
        // buffers stalled for 340 ms, and dropping as many later for 200 ms.
        std::unique_ptr<Rhi::Buffer> CreatePooledBuffer(uint32_t size, const char* name) override
        {
            int32_t c = 0;
            while (c < kPoolClasses && (uint64_t(kPoolUnit) << c) < size)
                c++;
            if (c == kPoolClasses)
                return CreateBuffer(size, name);
            auto b = std::make_unique<D3D12Buffer>();
            b->owner = m_self;
            b->size = size;
            b->pool_class = c;
            if (std::vector<ComPtr<ID3D12Resource>>& free = m_pool_free[c]; !free.empty())
            {
                b->resource = std::move(free.back());
                free.pop_back();
                return b; // in COMMON: buffers decay to it when the commands that used them finish
            }
            const uint64_t bytes = uint64_t(kPoolUnit) << c;
            if (m_pool_heaps.empty() || m_pool_used + bytes > kPoolHeap)
            {
                D3D12_HEAP_DESC hd{};
                hd.SizeInBytes = kPoolHeap;
                hd.Properties.Type = D3D12_HEAP_TYPE_DEFAULT;
                hd.Alignment = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;
                hd.Flags = D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS | D3D12_HEAP_FLAG_CREATE_NOT_ZEROED;
                ComPtr<ID3D12Heap> heap;
                if (!Check(m_device->CreateHeap(&hd, IID_PPV_ARGS(&heap)), "CreateHeap (pooled buffers)"))
                    return nullptr;
                heap->SetName(L"pooled buffers");
                m_pool_heaps.push_back(std::move(heap));
                m_pool_used = 0;
                if (m_pool_heaps.size() % 16 == 0)
                    LOG_GPU(INFO, "D3D12: pooled buffers use %llu MB", static_cast<unsigned long long>(m_pool_heaps.size() * (kPoolHeap >> 20)));
            }
            D3D12_RESOURCE_DESC rd = BufferDesc(bytes);
            rd.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS; // as CreateBuffer
            if (!Check(m_device->CreatePlacedResource(m_pool_heaps.back().Get(), m_pool_used, &rd, D3D12_RESOURCE_STATE_COMMON, nullptr,
                                                      IID_PPV_ARGS(&b->resource)),
                       "CreatePlacedResource (pooled buffer)"))
                return nullptr;
            m_pool_used += bytes;
            b->resource->SetName(L"pooled buffer");
            return b;
        }

        void CopyBuffer(Rhi::Buffer& dst, uint32_t dst_offset, Rhi::Buffer& src, uint32_t src_offset, uint32_t size) override
        {
            Census("copy");
            auto& d = static_cast<D3D12Buffer&>(dst);
            auto& s = static_cast<D3D12Buffer&>(src);
            if (size == 0 || &d == &s || dst_offset + uint64_t(size) > d.size || src_offset + uint64_t(size) > s.size ||
                !EnsureOpen())
                return;
            Use(s, D3D12_RESOURCE_STATE_COPY_SOURCE);
            Use(d, D3D12_RESOURCE_STATE_COPY_DEST);
            m_list->CopyBufferRegion(d.resource.Get(), dst_offset, s.resource.Get(), src_offset, size);
        }

        static uint32_t TexelBytes(Rhi::Format format)
        {
            switch (format)
            {
            case Rhi::Format::R8_UNORM: return 1;
            case Rhi::Format::R8G8_UNORM: return 2;
            case Rhi::Format::R8G8B8A8_UNORM:
            case Rhi::Format::R8G8B8A8_SNORM:
            case Rhi::Format::R8G8B8A8_UINT:
            case Rhi::Format::R10G10B10A2_UNORM:
            case Rhi::Format::R16G16_FLOAT:
            case Rhi::Format::R32_FLOAT: return 4;
            case Rhi::Format::R16G16B16A16_FLOAT:
            case Rhi::Format::R32G32_FLOAT: return 8;
            case Rhi::Format::R32G32B32_FLOAT: return 12;
            case Rhi::Format::R32G32B32A32_FLOAT: return 16;
            default: return 0;
            }
        }

        uint64_t RequestRead(Rhi::Texture& texture) override
        {
            auto& t = static_cast<D3D12Texture&>(texture);
            const uint32_t texel = TexelBytes(t.format);
            if (texel == 0 || t.kind != Rhi::TextureKind::Texture2D || !EnsureOpen())
                return 0;
            PendingRead r;
            UINT64 bytes = 0;
            const D3D12_RESOURCE_DESC rd = t.resource->GetDesc();
            m_device->GetCopyableFootprints(&rd, 0, 1, 0, &r.footprint, nullptr, nullptr, &bytes);
            // A buffer from an earlier read if one is big enough (reads made every frame).
            for (size_t i = 0; i < m_read_pool.size() && r.buffer == nullptr; i++)
                if (m_read_pool[i]->GetDesc().Width >= bytes)
                {
                    r.buffer = std::move(m_read_pool[i]);
                    m_read_pool.erase(m_read_pool.begin() + ptrdiff_t(i));
                }
            D3D12_HEAP_PROPERTIES heap{};
            heap.Type = D3D12_HEAP_TYPE_READBACK;
            const D3D12_RESOURCE_DESC bd = BufferDesc(bytes);
            if (r.buffer == nullptr &&
                !Check(m_device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                         IID_PPV_ARGS(&r.buffer)),
                       "CreateCommittedResource (readback)"))
                return 0;
            Use(t, D3D12_RESOURCE_STATE_COPY_SOURCE);
            D3D12_TEXTURE_COPY_LOCATION dst{r.buffer.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, {}};
            dst.PlacedFootprint = r.footprint;
            D3D12_TEXTURE_COPY_LOCATION src{t.resource.Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}};
            src.SubresourceIndex = 0;
            m_list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
            r.ticket = m_next_read++;
            r.fence_value = m_fence_counter + 1; // the frame being recorded
            r.row_bytes = t.width * texel;
            r.rows = t.height;
            // Reads never fetched (their requester went away) go, oldest first; the GPU may still
            // write their buffers, so those are released through RetireResource.
            if (m_reads.size() >= 64)
            {
                RetireResource(std::move(m_reads.front().buffer));
                m_reads.erase(m_reads.begin());
            }
            m_reads.push_back(std::move(r));
            return m_reads.back().ticket;
        }

        bool FetchRead(uint64_t ticket, std::vector<uint8_t>& data) override
        {
            for (size_t i = 0; i < m_reads.size(); i++)
            {
                PendingRead& r = m_reads[i];
                if (r.ticket != ticket)
                    continue;
                if (m_fence->GetCompletedValue() < r.fence_value)
                    return false;
                void* mapped = nullptr;
                const bool ok = Check(r.buffer->Map(0, nullptr, &mapped), "Map (readback)");
                if (ok)
                {
                    data.resize(size_t(r.row_bytes) * r.rows);
                    for (uint32_t y = 0; y < r.rows; y++)
                        memcpy(&data[size_t(y) * r.row_bytes], static_cast<const uint8_t*>(mapped) + r.footprint.Offset + uint64_t(y) * r.footprint.Footprint.RowPitch,
                               r.row_bytes);
                    const D3D12_RANGE none{0, 0};
                    r.buffer->Unmap(0, &none);
                }
                if (m_read_pool.size() < 8)
                    m_read_pool.push_back(std::move(r.buffer)); // the GPU is done with it
                m_reads.erase(m_reads.begin() + ptrdiff_t(i));
                return ok;
            }
            return false;
        }

        void UploadBuffer(Rhi::Buffer& buffer, uint32_t offset, const void* data, uint32_t size) override
        {
            Census("upload");
            auto& b = static_cast<D3D12Buffer&>(buffer);
            Upload u;
            if (size == 0 || offset + uint64_t(size) > b.size || !EnsureOpen() || !Allocate(size, 16, u))
                return;
            memcpy(u.cpu, data, size);
            Use(b, D3D12_RESOURCE_STATE_COPY_DEST);
            m_list->CopyBufferRegion(b.resource.Get(), offset, u.resource, u.offset, size);
        }

        void SetVertexBuffer(uint32_t slot, Rhi::Buffer& buffer, uint32_t offset, uint32_t size, uint32_t stride) override
        {
            auto& b = static_cast<D3D12Buffer&>(buffer);
            if (!EnsureOpen())
                return;
            Use(b, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER | D3D12_RESOURCE_STATE_INDEX_BUFFER);
            const D3D12_VERTEX_BUFFER_VIEW view{b.resource->GetGPUVirtualAddress() + offset, size, stride};
            if (slot < std::size(m_bound.vertex_buffers))
            {
                if (memcmp(&m_bound.vertex_buffers[slot], &view, sizeof(view)) == 0)
                    return;
                m_bound.vertex_buffers[slot] = view;
            }
            m_list->IASetVertexBuffers(slot, 1, &view);
        }

        void SetIndexBuffer(Rhi::Buffer& buffer, uint32_t offset, uint32_t size, bool index32) override
        {
            auto& b = static_cast<D3D12Buffer&>(buffer);
            if (!EnsureOpen())
                return;
            Use(b, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER | D3D12_RESOURCE_STATE_INDEX_BUFFER);
            const D3D12_INDEX_BUFFER_VIEW view{b.resource->GetGPUVirtualAddress() + offset, size,
                                               index32 ? DXGI_FORMAT_R32_UINT : DXGI_FORMAT_R16_UINT};
            if (memcmp(&m_bound.index_buffer, &view, sizeof(view)) == 0)
                return;
            m_bound.index_buffer = view;
            m_list->IASetIndexBuffer(&view);
        }

        // Debug layer messages (--gpu-validation) since the last drain, to the log: after each
        // present and when a creation fails. The first 5 of each message ID are logged, then
        // every 1000th, with its count.
        void DrainDebugMessages()
        {
            if (m_info_queue == nullptr)
                return;
            std::lock_guard lock(m_debug_message_mutex); // presents and pipeline creation threads
            const UINT64 count = m_info_queue->GetNumStoredMessages();
            for (UINT64 i = 0; i < count; i++)
            {
                SIZE_T size = 0;
                m_info_queue->GetMessage(i, nullptr, &size);
                std::vector<uint8_t> storage(size);
                auto* message = reinterpret_cast<D3D12_MESSAGE*>(storage.data());
                if (FAILED(m_info_queue->GetMessage(i, message, &size)))
                    continue;
                const uint64_t seen = ++m_debug_message_counts[message->ID];
                if (seen > 5 && seen % 1000 != 0)
                    continue;
                if (message->Severity <= D3D12_MESSAGE_SEVERITY_ERROR)
                    LOG_GPU(ERROR, "D3D12 debug layer (ID %d, seen %llu times): %s", int(message->ID),
                            static_cast<unsigned long long>(seen), message->pDescription);
                else
                    LOG_GPU(WARN, "D3D12 debug layer (ID %d, seen %llu times): %s", int(message->ID),
                            static_cast<unsigned long long>(seen), message->pDescription);
            }
            m_info_queue->ClearStoredMessages();
        }

        std::unique_ptr<Rhi::Pipeline> CreatePipeline(const Rhi::PipelineDesc& desc) override
        {
            if (desc.stream_output)
                return CreateStreamOutputPipeline(desc);
            auto p = std::make_unique<D3D12Pipeline>();
            p->owner = m_self;
            std::vector<D3D12_INPUT_ELEMENT_DESC> elements;
            for (const auto& e : desc.elements)
                elements.push_back({"TEXCOORD", e.semantic_index, ToDxgi(e.format), e.slot, e.offset,
                                    D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0});
            D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
            pd.Flags = m_pso_flags; // opacity micromaps for ray queries (QueryCapabilities)
            pd.pRootSignature = m_root_signature.Get();
            pd.VS = {desc.vertex_shader->data(), desc.vertex_shader->size()};
            pd.PS = {desc.pixel_shader->data(), desc.pixel_shader->size()};
            auto& rt = pd.BlendState.RenderTarget[0];
            rt.BlendEnable = desc.blend ? TRUE : FALSE;
            rt.SrcBlend = ToD3D(desc.src);
            rt.DestBlend = ToD3D(desc.dst);
            rt.BlendOp = ToD3D(desc.op);
            rt.SrcBlendAlpha = ToD3DAlpha(desc.src_alpha);
            rt.DestBlendAlpha = ToD3DAlpha(desc.dst_alpha);
            rt.BlendOpAlpha = ToD3D(desc.op_alpha);
            rt.LogicOp = D3D12_LOGIC_OP_NOOP;
            rt.RenderTargetWriteMask = desc.write_mask & 0xF;
            if (desc.second_format != Rhi::Format::Unknown)
            {
                pd.BlendState.IndependentBlendEnable = TRUE;
                auto& second = pd.BlendState.RenderTarget[1];
                second.BlendEnable = FALSE;
                second.SrcBlend = second.SrcBlendAlpha = D3D12_BLEND_ONE;
                second.DestBlend = second.DestBlendAlpha = D3D12_BLEND_ZERO;
                second.BlendOp = second.BlendOpAlpha = D3D12_BLEND_OP_ADD;
                second.LogicOp = D3D12_LOGIC_OP_NOOP;
                second.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
            }
            pd.SampleMask = UINT_MAX;
            pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
            pd.RasterizerState.CullMode = desc.cull == Rhi::CullMode::None    ? D3D12_CULL_MODE_NONE
                                          : desc.cull == Rhi::CullMode::Front ? D3D12_CULL_MODE_FRONT
                                                                              : D3D12_CULL_MODE_BACK;
            pd.RasterizerState.FrontCounterClockwise = desc.front_ccw ? TRUE : FALSE;
            pd.RasterizerState.DepthClipEnable = desc.depth_clip ? TRUE : FALSE;
            if (desc.depth_format != Rhi::Format::Unknown)
            {
                pd.DSVFormat = ToDxgi(desc.depth_format);
                pd.DepthStencilState.DepthEnable = desc.depth_test || desc.depth_write ? TRUE : FALSE;
                pd.DepthStencilState.DepthWriteMask = desc.depth_write ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
                pd.DepthStencilState.DepthFunc =
                    desc.depth_test ? D3D12_COMPARISON_FUNC(D3D12_COMPARISON_FUNC_NEVER + uint32_t(desc.depth_func))
                                    : D3D12_COMPARISON_FUNC_ALWAYS;
                auto& ds = pd.DepthStencilState;
                ds.StencilEnable = desc.stencil_test ? TRUE : FALSE;
                ds.StencilReadMask = desc.stencil_read_mask;
                ds.StencilWriteMask = desc.stencil_write_mask;
                // Rhi::StencilOp and CompareFunc follow the D3D12 enums' order, offset by one.
                auto face = [](const Rhi::StencilFace& f) {
                    return D3D12_DEPTH_STENCILOP_DESC{D3D12_STENCIL_OP(D3D12_STENCIL_OP_KEEP + uint32_t(f.fail)),
                                                      D3D12_STENCIL_OP(D3D12_STENCIL_OP_KEEP + uint32_t(f.depth_fail)),
                                                      D3D12_STENCIL_OP(D3D12_STENCIL_OP_KEEP + uint32_t(f.pass)),
                                                      D3D12_COMPARISON_FUNC(D3D12_COMPARISON_FUNC_NEVER + uint32_t(f.func))};
                };
                ds.FrontFace = face(desc.front);
                ds.BackFace = face(desc.back);
            }
            pd.InputLayout = {elements.data(), UINT(elements.size())};
            pd.NumRenderTargets = 1;
            pd.RTVFormats[0] = ToDxgi(desc.color_format);
            if (desc.second_format != Rhi::Format::Unknown)
            {
                pd.NumRenderTargets = 2;
                pd.RTVFormats[1] = ToDxgi(desc.second_format);
            }
            pd.SampleDesc.Count = 1;
            switch (desc.topology)
            {
            case Rhi::Topology::PointList:
                pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT;
                p->topology = D3D_PRIMITIVE_TOPOLOGY_POINTLIST;
                break;
            case Rhi::Topology::LineList:
            case Rhi::Topology::LineStrip:
                pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE;
                p->topology = desc.topology == Rhi::Topology::LineList ? D3D_PRIMITIVE_TOPOLOGY_LINELIST
                                                                       : D3D_PRIMITIVE_TOPOLOGY_LINESTRIP;
                break;
            case Rhi::Topology::TriangleList:
            case Rhi::Topology::TriangleStrip:
                pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
                p->topology = desc.topology == Rhi::Topology::TriangleList ? D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST
                                                                           : D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP;
                break;
            }
            // Pipeline library name: a hash of the shaders and every state field (the input
            // layout's semantic name pointers excluded: always "TEXCOORD").
            wchar_t library_name[24] = {};
            uint64_t library_hash = 0;
            if (m_library != nullptr)
            {
                XXH3_state_t* state = XXH3_createState();
                XXH3_64bits_reset(state);
                XXH3_64bits_update(state, &kRootSignatureVersion, sizeof(kRootSignatureVersion));
                XXH3_64bits_update(state, desc.vertex_shader->data(), desc.vertex_shader->size());
                XXH3_64bits_update(state, desc.pixel_shader->data(), desc.pixel_shader->size());
                for (const auto& e : elements)
                {
                    const uint32_t fields[5] = {e.SemanticIndex, uint32_t(e.Format), e.InputSlot, e.AlignedByteOffset, uint32_t(e.InputSlotClass)};
                    XXH3_64bits_update(state, fields, sizeof(fields));
                }
                XXH3_64bits_update(state, &pd.BlendState, sizeof(pd.BlendState));
                XXH3_64bits_update(state, &pd.SampleMask, sizeof(pd.SampleMask));
                XXH3_64bits_update(state, &pd.RasterizerState, sizeof(pd.RasterizerState));
                XXH3_64bits_update(state, &pd.DepthStencilState, sizeof(pd.DepthStencilState));
                XXH3_64bits_update(state, &pd.PrimitiveTopologyType, sizeof(pd.PrimitiveTopologyType));
                XXH3_64bits_update(state, &pd.NumRenderTargets, sizeof(pd.NumRenderTargets));
                XXH3_64bits_update(state, pd.RTVFormats, sizeof(pd.RTVFormats));
                XXH3_64bits_update(state, &pd.DSVFormat, sizeof(pd.DSVFormat));
                XXH3_64bits_update(state, &pd.SampleDesc, sizeof(pd.SampleDesc));
                library_hash = XXH3_64bits_digest(state);
                swprintf(library_name, 24, L"%016llx", static_cast<unsigned long long>(library_hash));
                XXH3_freeState(state);
                {
                    std::lock_guard lock(m_prebuilt_mutex);
                    if (auto it = m_prebuilt.find(library_hash); it != m_prebuilt.end())
                    {
                        p->state = std::move(it->second);
                        m_prebuilt.erase(it);
                        m_library_hits++, m_prebuilt_hits++;
                        return p;
                    }
                }
                std::lock_guard lock(m_library_mutex);
                // Only names the library holds (the manifest lists them): a miss would be a
                // debug layer warning.
                if (m_manifest_names.count(library_hash) != 0 &&
                    SUCCEEDED(m_library->LoadGraphicsPipeline(library_name, &pd, IID_PPV_ARGS(&p->state))))
                {
                    m_library_hits++;
                    RecordManifest(library_hash, pd);
                    return p;
                }
            }
            if (!Check(m_device->CreateGraphicsPipelineState(&pd, IID_PPV_ARGS(&p->state)), "CreateGraphicsPipelineState"))
            {
                std::string layout;
                for (const auto& e : desc.elements)
                    layout += " TEXCOORD" + std::to_string(e.semantic_index) + ":fmt" + std::to_string(int(e.format)) + "@" +
                              std::to_string(e.slot) + "+" + std::to_string(e.offset);
                LOG_GPU(ERROR, "  pipeline: blend %d %d/%d/%d %d/%d/%d, VS %zu bytes, PS %zu bytes, colour fmt %d, depth fmt %d, topology %d, layout:%s",
                        int(desc.blend), int(desc.src), int(desc.dst), int(desc.op), int(desc.src_alpha), int(desc.dst_alpha), int(desc.op_alpha),
                        desc.vertex_shader->size(), desc.pixel_shader->size(), int(desc.color_format), int(desc.depth_format),
                        int(desc.topology), layout.c_str());
                DrainDebugMessages();
                return nullptr;
            }
            if (m_library != nullptr)
            {
                std::lock_guard lock(m_library_mutex);
                if (SUCCEEDED(m_library->StorePipeline(library_name, p->state.Get())))
                    m_library_misses++, m_library_dirty = true;
                RecordManifest(library_hash, pd);
            }
            return p;
        }

        void ClearTexture(Rhi::Texture& target, const float rgba[4], const Rhi::Rect* rect) override
        {
            Census("clear");
            auto& t = static_cast<D3D12Texture&>(target);
            if (t.rtv < 0 || !EnsureOpen())
                return;
            Use(t, D3D12_RESOURCE_STATE_RENDER_TARGET);
            const D3D12_RECT r = rect != nullptr ? D3D12_RECT{rect->left, rect->top, rect->right, rect->bottom} : D3D12_RECT{};
            m_list->ClearRenderTargetView(Rtv(uint32_t(t.rtv)), rgba, rect != nullptr ? 1 : 0, rect != nullptr ? &r : nullptr);
        }

        void ClearDepth(Rhi::Texture& depth, float value, uint8_t stencil, const Rhi::Rect* rect) override
        {
            Census("clear");
            auto& t = static_cast<D3D12Texture&>(depth);
            if (t.dsv < 0 || !EnsureOpen())
                return;
            Use(t, D3D12_RESOURCE_STATE_DEPTH_WRITE);
            const D3D12_RECT r = rect != nullptr ? D3D12_RECT{rect->left, rect->top, rect->right, rect->bottom} : D3D12_RECT{};
            m_list->ClearDepthStencilView(Dsv(uint32_t(t.dsv)), D3D12_CLEAR_FLAG_DEPTH | D3D12_CLEAR_FLAG_STENCIL, value, stencil,
                                          rect != nullptr ? 1 : 0, rect != nullptr ? &r : nullptr);
        }

        void CopyTexture(Rhi::Texture& dst, uint32_t dst_x, uint32_t dst_y, Rhi::Texture& src, uint32_t src_x, uint32_t src_y,
                         uint32_t width, uint32_t height) override
        {
            Census("copy");
            auto& d = static_cast<D3D12Texture&>(dst);
            auto& s = static_cast<D3D12Texture&>(src);
            if (!EnsureOpen() || &d == &s)
                return;
            // Clip to both textures.
            width = std::min({width, s.width - std::min(src_x, s.width), d.width - std::min(dst_x, d.width)});
            height = std::min({height, s.height - std::min(src_y, s.height), d.height - std::min(dst_y, d.height)});
            if (width == 0 || height == 0)
                return;
            Use(s, D3D12_RESOURCE_STATE_COPY_SOURCE);
            Use(d, D3D12_RESOURCE_STATE_COPY_DEST);
            D3D12_TEXTURE_COPY_LOCATION dl{}, sl{};
            dl.pResource = d.resource.Get();
            dl.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            sl.pResource = s.resource.Get();
            sl.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            const D3D12_BOX box{src_x, src_y, 0, src_x + width, src_y + height, 1};
            m_list->CopyTextureRegion(&dl, dst_x, dst_y, 0, &sl, &box);
        }

        void CopyStencil(Rhi::Texture& dst, Rhi::Texture& depth_stencil) override
        {
            Census("copy");
            auto& d = static_cast<D3D12Texture&>(dst);
            auto& s = static_cast<D3D12Texture&>(depth_stencil);
            if (!EnsureOpen() || s.format != Rhi::Format::D32_FLOAT_S8 || d.format != Rhi::Format::R8_UNORM || d.width != s.width ||
                d.height != s.height)
                return;
            // Plane 1 of a D32_FLOAT_S8X24 resource is the stencil, an R8_TYPELESS plane: a copy
            // into a texture of that family (R8_UNORM) is a plain byte copy.
            Use(s, D3D12_RESOURCE_STATE_COPY_SOURCE);
            Use(d, D3D12_RESOURCE_STATE_COPY_DEST);
            D3D12_TEXTURE_COPY_LOCATION dl{}, sl{};
            dl.pResource = d.resource.Get();
            dl.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            sl.pResource = s.resource.Get();
            sl.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            sl.SubresourceIndex = 1;
            m_list->CopyTextureRegion(&dl, 0, 0, 0, &sl, nullptr);
        }

        void SetRenderTarget(Rhi::Texture& target, Rhi::Texture* depth) override
        {
            auto& t = static_cast<D3D12Texture&>(target);
            if (t.rtv >= 0)
                m_current_rt = &t;
            auto* d = static_cast<D3D12Texture*>(depth);
            m_current_depth = d != nullptr && d->dsv >= 0 ? d : nullptr;
            m_current_rt2 = nullptr;
        }

        void SetRenderTargets(Rhi::Texture& target, Rhi::Texture& second, Rhi::Texture* depth) override
        {
            SetRenderTarget(target, depth);
            auto& s = static_cast<D3D12Texture&>(second);
            m_current_rt2 = s.rtv >= 0 ? &s : nullptr;
        }

        void SetViewport(float x, float y, float width, float height, float nearest, float farthest) override
        {
            m_viewport = {x, y, width, height, nearest, farthest};
        }

        void SetScissor(int32_t left, int32_t top, int32_t right, int32_t bottom) override
        {
            m_scissor = {left, top, right, bottom};
        }

        void SetPipeline(Rhi::Pipeline& pipeline) override { m_current_pipeline = &static_cast<D3D12Pipeline&>(pipeline); }

        void SetStencilRef(uint8_t ref) override { m_stencil_ref = ref; }

        void SetConstants(Rhi::ConstantBlock block, const void* data, uint32_t size) override
        {
            Upload u;
            if (!EnsureOpen())
                return;
            // The same constants as the last draw's stay bound (many draws change one of the two sets).
            const uint32_t slot = uint32_t(block);
            const bool kept = slot < std::size(m_kept_constants) && size <= sizeof(m_kept_constants[0]);
            if (kept && m_bound.constant_bytes[slot] == size && memcmp(m_kept_constants[slot], data, size) == 0)
                return;
            if (!Allocate(size, D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT, u))
                return;
            memcpy(u.cpu, data, size);
            if (kept)
            {
                memcpy(m_kept_constants[slot], data, size);
                m_bound.constant_bytes[slot] = size;
            }
            m_list->SetGraphicsRootConstantBufferView(block == Rhi::ConstantBlock::Previous ? UINT(kRootPreviousConstants) : UINT(block), u.gpu);
        }

        void SetVertexBuffer(uint32_t slot, const void* data, uint32_t size, uint32_t stride) override
        {
            Upload u;
            if (!EnsureOpen() || !Allocate(size, 16, u))
                return;
            memcpy(u.cpu, data, size);
            const D3D12_VERTEX_BUFFER_VIEW view{u.gpu, size, stride};
            if (slot < std::size(m_bound.vertex_buffers))
                m_bound.vertex_buffers[slot] = view;
            m_list->IASetVertexBuffers(slot, 1, &view);
        }

        void SetIndexBuffer(const void* data, uint32_t size, bool index32) override
        {
            Upload u;
            if (!EnsureOpen() || !Allocate(size, 16, u))
                return;
            memcpy(u.cpu, data, size);
            const D3D12_INDEX_BUFFER_VIEW view{u.gpu, size, index32 ? DXGI_FORMAT_R32_UINT : DXGI_FORMAT_R16_UINT};
            m_bound.index_buffer = view;
            m_list->IASetIndexBuffer(&view);
        }

        void CountPixels(uint64_t tag) override { m_count_next = tag; }
        bool PixelsCounted(uint64_t tag, uint64_t& pixels) const override
        {
            const auto it = m_counted.find(tag);
            if (it == m_counted.end())
                return false;
            pixels = it->second;
            return true;
        }

        void Draw(uint32_t vertex_count, uint32_t first_vertex) override
        {
            Census("draw");
            if (PrepareDraw())
                Counted([&] { m_list->DrawInstanced(vertex_count, 1, first_vertex, 0); });
            m_count_next.reset(); // also of a draw that could not be made
        }

        void DrawIndexed(uint32_t index_count, int32_t base_vertex) override
        {
            Census("draw");
            if (PrepareDraw())
                Counted([&] { m_list->DrawIndexedInstanced(index_count, 1, 0, base_vertex, 0); });
            m_count_next.reset(); // also of a draw that could not be made
        }

    private:
        struct Frame
        {
            ComPtr<ID3D12CommandAllocator> allocator;
            ComPtr<ID3D12Resource> upload;
            uint8_t* upload_cpu = nullptr;
            D3D12_GPU_VIRTUAL_ADDRESS upload_gpu = 0;
            uint64_t upload_used = 0;
            uint64_t upload_size = kUploadRingSize; // grown when a frame needs more (EnsureOpen)
            uint64_t overflow_bytes = 0;            // allocated beyond the ring by the slot's last frame
            uint64_t fence_value = 0;
            std::vector<ComPtr<ID3D12Resource>> overflow; // upload buffers beyond the ring
            bool timed = false; // its start and end timestamps were resolved (GpuFrameMs)
            std::vector<uint64_t> counted; // the tags of its counting draws (CountPixels)
            bool counts_resolved = false;
        };

    public:
        // A texture is destroyed (its owner's unique_ptr): frames recorded or in flight may still
        // use it, so its resource and descriptor slots are kept until the GPU has passed the
        // frame being recorded now (fence m_fence_counter + 1), then the slots are reused
        // (FreeRetired). It is also dropped from this frame's pending views and bound targets.
        void ReleaseTexture(D3D12Texture& t)
        {
            m_pending_srv.erase(std::remove(m_pending_srv.begin(), m_pending_srv.end(), &t), m_pending_srv.end());
            if (m_current_rt == &t)
                m_current_rt = nullptr;
            if (m_current_rt2 == &t)
                m_current_rt2 = nullptr;
            if (m_current_depth == &t)
                m_current_depth = nullptr;
            Retired r;
            r.fence_value = m_fence_counter + 1;
            r.resource = std::move(t.resource);
            for (const auto& [swizzle, index] : t.views)
                r.srv.push_back(index);
            r.rtv = t.rtv;
            r.dsv = t.dsv;
            if (t.uav >= 0)
                r.srv.push_back(uint32_t(t.uav));
            std::lock_guard lock(m_retired_mutex);
            m_retired.push_back(std::move(r));
        }

        bool IsStreamOutput(const D3D12Buffer& b) const { return m_stream_output == &b; }
        void SetStreamOutputNone() { m_stream_output = nullptr; }

        // A buffer resource the GPU may still use (a grown acceleration structure's old one, a
        // destroyed buffer's).
        void RetireResource(ComPtr<ID3D12Resource> resource, int32_t pool_class = -1)
        {
            if (resource == nullptr)
                return;
            Retired r;
            r.fence_value = m_fence_counter + 1;
            r.resource = std::move(resource);
            r.pool_class = pool_class;
            std::lock_guard lock(m_retired_mutex);
            m_retired.push_back(std::move(r));
        }

        // A destroyed pipeline, which the frames in flight may still draw with.
        void RetirePipeline(ComPtr<ID3D12PipelineState> state, ComPtr<ID3D12RootSignature> root = nullptr)
        {
            if (state == nullptr)
                return;
            Retired r;
            r.fence_value = m_fence_counter + 1;
            r.pipeline = std::move(state);
            r.root = std::move(root);
            std::lock_guard lock(m_retired_mutex);
            m_retired.push_back(std::move(r));
        }

    private:
        struct Retired
        {
            uint64_t fence_value = 0;
            ComPtr<ID3D12Resource> resource;
            ComPtr<ID3D12PipelineState> pipeline;
            ComPtr<ID3D12RootSignature> root; // of a compute pipeline with fixed bindings
            std::vector<uint32_t> srv;
            int32_t rtv = -1, dsv = -1;
            int32_t pool_class = -1; // back to CreatePooledBuffer's free list
        };
        void FreeRetired()
        {
            const uint64_t done = m_fence->GetCompletedValue();
            const auto t0 = std::chrono::steady_clock::now();
            struct Report // releases that held a frame up
            {
                std::chrono::steady_clock::time_point t0;
                size_t freed = 0;
                ~Report()
                {
                    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                    if (ms > 5)
                        LOG_GPU(INFO, "D3D12: releasing %zu resources took %.1f ms", freed, ms);
                }
            } report{t0};
            std::lock_guard lock(m_retired_mutex);
            while (!m_retired.empty() && m_retired.front().fence_value <= done)
            {
                report.freed++;
                Retired& r = m_retired.front();
                for (uint32_t i : r.srv)
                    m_free_srv.push_back(int32_t(i));
                if (r.rtv >= 0)
                    m_free_rtv.push_back(r.rtv);
                if (r.dsv >= 0)
                    m_free_dsv.push_back(r.dsv);
                if (r.pool_class >= 0)
                    m_pool_free[r.pool_class].push_back(std::move(r.resource));
                m_retired.pop_front();
            }
        }
        static int32_t TakeFree(std::vector<int32_t>& free, uint32_t& next)
        {
            if (!free.empty())
            {
                const int32_t i = free.back();
                free.pop_back();
                return i;
            }
            return int32_t(next++);
        }

        // GPU frame time (GpuFrameMs, for dynamic resolution): a timestamp when a frame's command
        // list opens and one before it closes, two per frame slot, resolved into a readback
        // buffer and read when the slot is next used (its fence has passed by then).
        void CreateFrameTimer()
        {
            UINT64 frequency = 0;
            if (FAILED(m_queue->GetTimestampFrequency(&frequency)) || frequency == 0)
            {
                LOG_GPU(WARN, "D3D12: no GPU timestamp frequency; GPU frame time unknown");
                return;
            }
            D3D12_QUERY_HEAP_DESC qd{};
            qd.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
            qd.Count = kFramesInFlight * 2;
            D3D12_HEAP_PROPERTIES heap{};
            heap.Type = D3D12_HEAP_TYPE_READBACK;
            const D3D12_RESOURCE_DESC rd = BufferDesc(uint64_t(kFramesInFlight) * 16);
            if (!Check(m_device->CreateQueryHeap(&qd, IID_PPV_ARGS(&m_timestamps)), "CreateQueryHeap (timestamps)") ||
                !Check(m_device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                         IID_PPV_ARGS(&m_timestamp_readback)),
                       "CreateCommittedResource (timestamp readback)"))
            {
                m_timestamps.Reset();
                m_timestamp_readback.Reset();
                return;
            }
            m_ms_per_tick = 1000.0 / double(frequency);
        }
        void ReadFrameTime(Frame& f)
        {
            if (!f.timed || m_timestamp_readback == nullptr)
                return;
            f.timed = false;
            const D3D12_RANGE range{size_t(m_frame_slot) * 16, size_t(m_frame_slot) * 16 + 16};
            void* data = nullptr;
            if (FAILED(m_timestamp_readback->Map(0, &range, &data)))
                return;
            uint64_t t[2];
            memcpy(t, static_cast<const uint8_t*>(data) + range.Begin, sizeof(t));
            const D3D12_RANGE none{0, 0};
            m_timestamp_readback->Unmap(0, &none);
            if (t[1] > t[0])
                m_gpu_frame_ms.store(float(double(t[1] - t[0]) * m_ms_per_tick));
        }

        // Counting draws (CountPixels): kCountsPerFrame queries per frame slot, made at the first
        // use, resolved when the frame ends and read when the slot is next used.
        bool CreateCounts()
        {
            if (m_counts != nullptr)
                return true;
            D3D12_QUERY_HEAP_DESC qd{};
            qd.Type = D3D12_QUERY_HEAP_TYPE_OCCLUSION;
            qd.Count = kFramesInFlight * kCountsPerFrame;
            D3D12_HEAP_PROPERTIES heap{};
            heap.Type = D3D12_HEAP_TYPE_READBACK;
            const D3D12_RESOURCE_DESC rd = BufferDesc(uint64_t(qd.Count) * 8);
            if (Check(m_device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                        IID_PPV_ARGS(&m_count_readback)),
                      "CreateCommittedResource (pixel count readback)") &&
                Check(m_device->CreateQueryHeap(&qd, IID_PPV_ARGS(&m_counts)), "CreateQueryHeap (pixel counts)"))
                return true;
            m_counts.Reset();
            m_count_readback.Reset();
            return false;
        }
        template <typename F> void Counted(F&& draw)
        {
            const std::optional<uint64_t> tag = std::exchange(m_count_next, std::nullopt);
            Frame& f = m_frames[m_frame_slot];
            if (!tag || f.counted.size() >= kCountsPerFrame || !CreateCounts())
                return draw();
            const UINT query = m_frame_slot * kCountsPerFrame + UINT(f.counted.size());
            f.counted.push_back(*tag);
            m_list->BeginQuery(m_counts.Get(), D3D12_QUERY_TYPE_OCCLUSION, query);
            draw();
            m_list->EndQuery(m_counts.Get(), D3D12_QUERY_TYPE_OCCLUSION, query);
        }
        void ResolveCounts() // before the command list closes
        {
            Frame& f = m_frames[m_frame_slot];
            if (f.counted.empty())
                return;
            m_list->ResolveQueryData(m_counts.Get(), D3D12_QUERY_TYPE_OCCLUSION, m_frame_slot * kCountsPerFrame, UINT(f.counted.size()),
                                     m_count_readback.Get(), uint64_t(m_frame_slot) * kCountsPerFrame * 8);
            f.counts_resolved = true;
        }
        void ReadCounts(Frame& f)
        {
            m_counted.clear();
            if (std::exchange(f.counts_resolved, false))
            {
                const size_t begin = size_t(m_frame_slot) * kCountsPerFrame * 8;
                const D3D12_RANGE range{begin, begin + f.counted.size() * 8}, none{0, 0};
                void* data = nullptr;
                if (SUCCEEDED(m_count_readback->Map(0, &range, &data)))
                {
                    for (size_t i = 0; i < f.counted.size(); ++i)
                        memcpy(&m_counted[f.counted[i]], static_cast<const uint8_t*>(data) + begin + i * 8, 8);
                    m_count_readback->Unmap(0, &none);
                }
            }
            f.counted.clear();
        }

        struct Upload
        {
            uint8_t* cpu = nullptr;
            D3D12_GPU_VIRTUAL_ADDRESS gpu = 0;
            ID3D12Resource* resource = nullptr;
            uint64_t offset = 0;
        };

        static D3D12_CPU_DESCRIPTOR_HANDLE CpuHandle(ID3D12DescriptorHeap* heap, uint32_t size, uint32_t index)
        {
            D3D12_CPU_DESCRIPTOR_HANDLE h = heap->GetCPUDescriptorHandleForHeapStart();
            h.ptr += SIZE_T(index) * size;
            return h;
        }

        D3D12_CPU_DESCRIPTOR_HANDLE Rtv(uint32_t index) const { return CpuHandle(m_rtv_heap.Get(), m_rtv_size, index); }
        D3D12_CPU_DESCRIPTOR_HANDLE Dsv(uint32_t index) const { return CpuHandle(m_dsv_heap.Get(), m_dsv_size, index); }

        void Barrier(ID3D12Resource* resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after)
        {
            D3D12_RESOURCE_BARRIER b{};
            b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            b.Transition.pResource = resource;
            b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            b.Transition.StateBefore = before;
            b.Transition.StateAfter = after;
            m_list->ResourceBarrier(1, &b);
        }

        void Use(D3D12Buffer& b, D3D12_RESOURCE_STATES state)
        {
            if (b.state == state)
                return;
            Barrier(b.resource.Get(), b.state, state);
            b.state = state;
        }

        static D3D12_RESOURCE_DESC BufferDesc(uint64_t size)
        {
            D3D12_RESOURCE_DESC rd{};
            rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            rd.Width = size;
            rd.Height = 1;
            rd.DepthOrArraySize = 1;
            rd.MipLevels = 1;
            rd.SampleDesc.Count = 1;
            rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            return rd;
        }

        void Use(D3D12Texture& t, D3D12_RESOURCE_STATES state)
        {
            if (t.state == state)
                return;
            Barrier(t.resource.Get(), t.state, state);
            t.state = state;
        }

        // Textures whose views were handed out since the last draw are about to be sampled.
        void TransitionPending()
        {
            for (D3D12Texture* t : m_pending_srv)
                if (t != m_current_rt && t != m_current_rt2 && t != m_current_depth)
                    Use(*t, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            m_pending_srv.clear();
        }

        bool PrepareDraw()
        {
            if (!EnsureOpen() || m_current_pipeline == nullptr)
                return false;
            if (m_current_pipeline->stream_output)
            {
                // Capture draw: vertex shader and stream output only.
                m_bound = {};
                if (m_stream_output == nullptr)
                    return false;
                TransitionPending();
                m_list->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
                m_list->RSSetViewports(1, &m_viewport);
                m_list->RSSetScissorRects(1, &m_scissor);
                m_list->SetPipelineState(m_current_pipeline->state.Get());
                m_list->IASetPrimitiveTopology(m_current_pipeline->topology);
                return true;
            }
            // An empty scissor rectangle draws nothing (D3D12 always scissors; the debug layer
            // warns about such draws).
            if (m_current_rt == nullptr || m_scissor.left >= m_scissor.right || m_scissor.top >= m_scissor.bottom)
                return false;
            TransitionPending();
            Use(*m_current_rt, D3D12_RESOURCE_STATE_RENDER_TARGET);
            D3D12_CPU_DESCRIPTOR_HANDLE rtvs[2] = {Rtv(uint32_t(m_current_rt->rtv)), {}};
            UINT rtv_count = 1;
            if (m_current_rt2 != nullptr)
            {
                Use(*m_current_rt2, D3D12_RESOURCE_STATE_RENDER_TARGET);
                rtvs[rtv_count++] = Rtv(uint32_t(m_current_rt2->rtv));
            }
            D3D12_CPU_DESCRIPTOR_HANDLE dsv{};
            if (m_current_depth != nullptr)
            {
                Use(*m_current_depth, D3D12_RESOURCE_STATE_DEPTH_WRITE);
                dsv = Dsv(uint32_t(m_current_depth->dsv));
            }
            // Only what differs from the last draw (m_bound).
            if (!m_bound.targets || rtvs[0].ptr != m_bound.rtvs[0].ptr || rtvs[1].ptr != m_bound.rtvs[1].ptr || dsv.ptr != m_bound.dsv.ptr)
            {
                m_list->OMSetRenderTargets(rtv_count, rtvs, FALSE, dsv.ptr != 0 ? &dsv : nullptr);
                m_bound.targets = true;
                m_bound.rtvs[0] = rtvs[0];
                m_bound.rtvs[1] = rtvs[1];
                m_bound.dsv = dsv;
            }
            if (!m_bound.area || memcmp(&m_viewport, &m_bound.viewport, sizeof(m_viewport)) != 0 ||
                memcmp(&m_scissor, &m_bound.scissor, sizeof(m_scissor)) != 0)
            {
                m_list->RSSetViewports(1, &m_viewport);
                m_list->RSSetScissorRects(1, &m_scissor);
                m_bound.area = true;
                m_bound.viewport = m_viewport;
                m_bound.scissor = m_scissor;
            }
            if (m_bound.stencil_ref != int32_t(m_stencil_ref))
            {
                m_list->OMSetStencilRef(m_stencil_ref);
                m_bound.stencil_ref = int32_t(m_stencil_ref);
            }
            if (m_bound.pipeline != m_current_pipeline->state.Get())
            {
                m_list->SetPipelineState(m_current_pipeline->state.Get());
                m_bound.pipeline = m_current_pipeline->state.Get();
            }
            if (m_bound.topology != m_current_pipeline->topology)
            {
                m_list->IASetPrimitiveTopology(m_current_pipeline->topology);
                m_bound.topology = m_current_pipeline->topology;
            }
            return true;
        }

        // Open the frame's command list if it is not recording: wait until the frame slot's
        // previous use has finished, then reset its allocator and upload ring.
        // Descriptor heaps, root signature and the bindless tables (at the start of a frame, and
        // after Dear ImGui has drawn with its own root signature).
        void BindRootState()
        {
            m_bound = {};
            ID3D12DescriptorHeap* heaps[] = {m_srv_heap.Get(), m_sampler_heap.Get()};
            m_list->SetDescriptorHeaps(2, heaps);
            m_list->SetGraphicsRootSignature(m_root_signature.Get());
            // Also drop compute bindings left by an upscaler SDK (XeSS): the debug layer checks
            // their static descriptors on later draws, after the SDK has written the resources.
            m_list->SetComputeRootSignature(m_compute_root != nullptr ? m_compute_root.Get() : m_root_signature.Get());
            const D3D12_GPU_DESCRIPTOR_HANDLE srv = m_srv_heap->GetGPUDescriptorHandleForHeapStart();
            m_list->SetGraphicsRootDescriptorTable(kRootTextures2D, srv);
            m_list->SetGraphicsRootDescriptorTable(kRootTextures3D, srv);
            m_list->SetGraphicsRootDescriptorTable(kRootTexturesCube, srv);
            m_list->SetGraphicsRootDescriptorTable(kRootSamplers, m_sampler_heap->GetGPUDescriptorHandleForHeapStart());
            ApplyRasterRayBindings();
        }

        // After an SDK recorded compute work into the command list: our root state again, and
        // our graphics pipeline no longer assumed bound (the next draw sets it). Render targets
        // stay: compute work leaves the output-merger state alone.
        void ForgetListState()
        {
            BindRootState();
            m_current_pipeline = nullptr;
        }

        bool EnsureOpen()
        {
            if (m_open)
                return true;
            Frame& f = m_frames[m_frame_slot];
            WaitForFence(f.fence_value);
            ReadFrameTime(f);
            ReadCounts(f);
            FreeRetired();
            if (!Check(f.allocator->Reset(), "CommandAllocator::Reset") ||
                !Check(m_list->Reset(f.allocator.Get(), nullptr), "CommandList::Reset"))
                return false;
            if (m_timestamps != nullptr)
                m_list->EndQuery(m_timestamps.Get(), D3D12_QUERY_TYPE_TIMESTAMP, m_frame_slot * 2);
            // The slot's last frame went past its ring (each further upload then took a buffer of
            // its own, a committed resource per draw: Pocketbike Racer's full grid uploads about
            // 66 MB of constants a frame). Its GPU work is done (the fence above), so the ring is
            // made large enough now, up to kUploadRingMax.
            if (f.overflow_bytes != 0 && f.upload_size < kUploadRingMax)
            {
                uint64_t size = f.upload_size;
                while (size < f.upload_size + f.overflow_bytes && size < kUploadRingMax)
                    size *= 2;
                const uint64_t was = f.upload_size;
                f.upload_size = size;
                if (CreateUploadRing(f))
                    LOG_GPU(INFO, "D3D12: frame upload ring %u grown from %llu MB to %llu MB (the frame needed %llu MB)", m_frame_slot,
                            static_cast<unsigned long long>(was >> 20), static_cast<unsigned long long>(size >> 20),
                            static_cast<unsigned long long>((was + f.overflow_bytes) >> 20));
                else
                {
                    f.upload_size = was;
                    CreateUploadRing(f);
                }
            }
            f.overflow_bytes = 0;
            f.upload_used = 0;
            f.overflow.clear();
            m_fixed_views_used = 0;
            m_open = true;
            PIXBeginEvent(m_list.Get(), "Frame");
            m_raster_ray = {}; // set again by the frame that uses them (SetRasterRayBindings)
            BindRootState();
            m_current_rt = nullptr;
            m_current_rt2 = nullptr;
            m_current_depth = nullptr;
            m_current_pipeline = nullptr;
            return true;
        }

        bool Allocate(uint64_t size, uint64_t alignment, Upload& out)
        {
            Frame& f = m_frames[m_frame_slot];
            const uint64_t offset = (f.upload_used + alignment - 1) & ~(alignment - 1);
            if (offset + size > f.upload_size)
            {
                f.overflow_bytes += size;
                // Ring full: a dedicated upload buffer that lives until this frame slot is reused.
                if (!m_ring_full_logged)
                    LOG_GPU(INFO, "D3D12: frame upload ring (%llu MB) full; using extra upload buffers this frame",
                            static_cast<unsigned long long>(f.upload_size >> 20));
                m_ring_full_logged = true;
                D3D12_HEAP_PROPERTIES heap{};
                heap.Type = D3D12_HEAP_TYPE_UPLOAD;
                const D3D12_RESOURCE_DESC rd = BufferDesc(std::max<uint64_t>(size, 4));
                ComPtr<ID3D12Resource> resource;
                void* cpu = nullptr;
                if (!Check(m_device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_GENERIC_READ,
                                                             nullptr, IID_PPV_ARGS(&resource)),
                           "CreateCommittedResource (overflow upload)") ||
                    !Check(resource->Map(0, nullptr, &cpu), "Map (overflow upload)"))
                    return false;
                out.cpu = static_cast<uint8_t*>(cpu);
                out.gpu = resource->GetGPUVirtualAddress();
                out.resource = resource.Get();
                out.offset = 0;
                f.overflow.push_back(std::move(resource));
                return true;
            }
            f.upload_used = offset + size;
            out.cpu = f.upload_cpu + offset;
            out.gpu = f.upload_gpu + offset;
            out.resource = f.upload.Get();
            out.offset = offset;
            return true;
        }

        bool CreateUploadRing(Frame& f)
        {
            D3D12_HEAP_PROPERTIES heap{};
            heap.Type = D3D12_HEAP_TYPE_UPLOAD;
            D3D12_RESOURCE_DESC rd{};
            rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            rd.Width = f.upload_size;
            rd.Height = 1;
            rd.DepthOrArraySize = 1;
            rd.MipLevels = 1;
            rd.SampleDesc.Count = 1;
            rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            if (!Check(m_device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_GENERIC_READ,
                                                         nullptr, IID_PPV_ARGS(&f.upload)),
                       "CreateCommittedResource (upload ring)"))
                return false;
            f.upload->SetName(L"Frame upload ring");
            void* cpu = nullptr;
            if (!Check(f.upload->Map(0, nullptr, &cpu), "Map (upload ring)"))
                return false;
            f.upload_cpu = static_cast<uint8_t*>(cpu);
            f.upload_gpu = f.upload->GetGPUVirtualAddress();
            return true;
        }

        bool CreateHeaps()
        {
            D3D12_DESCRIPTOR_HEAP_DESC hd{};
            hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
            hd.NumDescriptors = kRenderTargetViewCount;
            if (!Check(m_device->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&m_rtv_heap)), "CreateDescriptorHeap (RTV)"))
                return false;
            hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
            hd.NumDescriptors = kDepthStencilViewCount;
            if (!Check(m_device->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&m_dsv_heap)), "CreateDescriptorHeap (DSV)"))
                return false;
            m_dsv_size = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
            hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
            hd.NumDescriptors = kShaderViewCount;
            hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
            if (!Check(m_device->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&m_srv_heap)), "CreateDescriptorHeap (SRV)"))
                return false;
            hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER;
            hd.NumDescriptors = kSamplerCount;
            if (!Check(m_device->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&m_sampler_heap)), "CreateDescriptorHeap (sampler)"))
                return false;
            m_rtv_size = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
            m_srv_size = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
            m_sampler_size = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
            return true;
        }

        bool CreateBackBufferViews()
        {
            for (uint32_t i = 0; i < kBackBufferCount; i++)
            {
                if (!Check(m_swap_chain->GetBuffer(i, IID_PPV_ARGS(&m_back_buffers[i])), "GetBuffer"))
                    return false;
                m_device->CreateRenderTargetView(m_back_buffers[i].Get(), nullptr, Rtv(i));
                m_back_buffers[i]->SetName(L"Swap chain back buffer");
            }
            return true;
        }

        bool CreateRootSignature()
        {
            D3D12_DESCRIPTOR_RANGE ranges[4]{};
            for (UINT i = 0; i < 3; i++)
            {
                ranges[i].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
                ranges[i].NumDescriptors = UINT_MAX; // unbounded
                ranges[i].RegisterSpace = i;
            }
            ranges[3].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER;
            ranges[3].NumDescriptors = UINT_MAX;
            ranges[3].RegisterSpace = 3;
            D3D12_ROOT_PARAMETER params[kRootParameterCount]{};
            for (UINT i = 0; i < 3; i++)
            {
                params[i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
                params[i].Descriptor.ShaderRegister = i;
                params[i].Descriptor.RegisterSpace = 4;
                params[i].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
            }
            for (UINT i = 0; i < 4; i++)
            {
                params[kRootTextures2D + i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                params[kRootTextures2D + i].DescriptorTable.NumDescriptorRanges = 1;
                params[kRootTextures2D + i].DescriptorTable.pDescriptorRanges = &ranges[i];
                params[kRootTextures2D + i].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
            }
            D3D12_ROOT_SIGNATURE_DESC rs{};
            params[kRootPreviousConstants].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
            params[kRootPreviousConstants].Descriptor.ShaderRegister = 3;
            params[kRootPreviousConstants].Descriptor.RegisterSpace = 4;
            params[kRootPreviousConstants].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
            for (UINT i = 0; i < 3; i++)
            {
                params[kRootRayScene + i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
                params[kRootRayScene + i].Descriptor.ShaderRegister = i;
                params[kRootRayScene + i].Descriptor.RegisterSpace = 5;
                params[kRootRayScene + i].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
            }
            params[kRootRayConstants].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
            params[kRootRayConstants].Descriptor.ShaderRegister = 5;
            params[kRootRayConstants].Descriptor.RegisterSpace = 4;
            params[kRootRayConstants].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
            rs.NumParameters = kRootParameterCount;
            rs.pParameters = params;
            // Stream output: the ray-tracing geometry capture (PipelineDesc::stream_output).
            rs.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT | D3D12_ROOT_SIGNATURE_FLAG_ALLOW_STREAM_OUTPUT;
            ComPtr<ID3DBlob> blob, errors;
            if (FAILED(D3D12SerializeRootSignature(&rs, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &errors)))
            {
                LOG_GPU(ERROR, "D3D12: root signature serialisation failed: %s",
                        errors != nullptr ? static_cast<const char*>(errors->GetBufferPointer()) : "?");
                return false;
            }
            return Check(m_device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(),
                                                       IID_PPV_ARGS(&m_root_signature)),
                         "CreateRootSignature");
        }

        // Bindless index 0: a black 1x1 texture and a point-clamp sampler, for unset slots.
        bool CreateDefaults()
        {
            Rhi::TextureDesc td;
            td.name = "Default black texture";
            m_black = CreateTexture(td);
            if (m_black == nullptr)
                return false;
            const uint32_t black = 0xFF000000;
            UploadTexture(*m_black, &black, 4, 0, 0);
            Rhi::SamplerDesc point;
            point.min = point.mag = Rhi::Filter::Point;
            if (TextureIndex(*m_black, Rhi::Swizzle{}) != 0 || SamplerIndex(point) != 0)
                return false;
            m_linear_clamp = SamplerIndex(Rhi::SamplerDesc{});
            return true;
        }

        void AllocOverlayView(D3D12_CPU_DESCRIPTOR_HANDLE& cpu, D3D12_GPU_DESCRIPTOR_HANDLE& gpu)
        {
            uint32_t n = 0;
            while (n < kOverlayViewCount && (m_overlay_views & (1u << n)) != 0)
                n++;
            if (n == kOverlayViewCount)
            {
                LOG_GPU(ERROR, "D3D12: out of overlay texture views (%u); the overlay shows a black texture", kOverlayViewCount);
                cpu = CpuHandle(m_srv_heap.Get(), m_srv_size, 0); // index 0: the black texture
                gpu = m_srv_heap->GetGPUDescriptorHandleForHeapStart();
                return;
            }
            m_overlay_views |= 1u << n;
            const uint32_t index = kShaderViewCount - kOverlayViewCount + n;
            cpu = CpuHandle(m_srv_heap.Get(), m_srv_size, index);
            gpu = m_srv_heap->GetGPUDescriptorHandleForHeapStart();
            gpu.ptr += uint64_t(index) * m_srv_size;
        }

        void FreeOverlayView(D3D12_CPU_DESCRIPTOR_HANDLE cpu)
        {
            const size_t start = m_srv_heap->GetCPUDescriptorHandleForHeapStart().ptr;
            const size_t index = (cpu.ptr - start) / m_srv_size;
            if (index >= kShaderViewCount - kOverlayViewCount && index < kShaderViewCount)
                m_overlay_views &= ~(1u << (index - (kShaderViewCount - kOverlayViewCount)));
        }

        bool CreateOverlayPipeline()
        {
            std::vector<uint8_t> vs, ps;
            std::string error;
            if (!Rhi::CompileD3D12Shader(std::string(kBlitCommon) + kBlitVertex, false, vs, error) ||
                !Rhi::CompileD3D12Shader(std::string(kBlitCommon) + (m_hdr ? std::string(kPq) + kOverlayPixelHdr : std::string(kOverlayPixel)),
                                         true, ps, error))
            {
                LOG_GPU(ERROR, "D3D12: overlay shader compilation failed: %s", error.c_str());
                return false;
            }
            Rhi::PipelineDesc pd;
            pd.vertex_shader = &vs;
            pd.pixel_shader = &ps;
            pd.color_format = m_hdr ? Rhi::Format::R10G10B10A2_UNORM : Rhi::Format::R8G8B8A8_UNORM;
            pd.blend = true;
            pd.src = Rhi::BlendFactor::SrcAlpha;
            pd.dst = Rhi::BlendFactor::InvSrcAlpha;
            pd.src_alpha = Rhi::BlendFactor::Zero;
            pd.dst_alpha = Rhi::BlendFactor::One;
            auto pipeline = CreatePipeline(pd);
            if (pipeline == nullptr)
                return false;
            m_overlay_blit = static_cast<D3D12Pipeline&>(*pipeline).state;
            return true;
        }

        // Within EndFrame's present pass: the overlay into its target, then blended onto the
        // back buffer (render target view back_rtv, in the render-target state).
        void DrawOverlay(D3D12_CPU_DESCRIPTOR_HANDLE back_rtv)
        {
            PIXScopedEvent event(m_list.Get(), "Overlay");
            if (m_overlay_target == nullptr || m_overlay_target->Width() != m_width || m_overlay_target->Height() != m_height)
            {
                Rhi::TextureDesc td;
                td.width = m_width;
                td.height = m_height;
                td.format = Rhi::Format::R8G8B8A8_UNORM;
                td.render_target = true;
                td.name = "overlay";
                m_overlay_target = CreateTexture(td);
                if (m_overlay_target == nullptr)
                    return;
            }
            auto& target = static_cast<D3D12Texture&>(*m_overlay_target);
            Use(target, D3D12_RESOURCE_STATE_RENDER_TARGET);
            const D3D12_CPU_DESCRIPTOR_HANDLE rtv = Rtv(uint32_t(target.rtv));
            const float clear[4] = {0, 0, 0, 0};
            m_list->ClearRenderTargetView(rtv, clear, 0, nullptr);
            m_bound = {};
            m_list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
            ImGui_ImplDX12_RenderDrawData(m_overlay_data, m_list.Get());
            BindRootState(); // Dear ImGui set its own root signature
            m_current_pipeline = nullptr;
            const struct
            {
                uint32_t texture, sampler;
                float paper_white, peak;
            } constants{TextureIndex(*m_overlay_target, Rhi::Swizzle{}), 0 /* point clamp */, m_paper_white, m_peak};
            TransitionPending();
            m_bound = {};
            m_list->OMSetRenderTargets(1, &back_rtv, FALSE, nullptr);
            const D3D12_VIEWPORT vp{0.0f, 0.0f, float(m_width), float(m_height), 0.0f, 1.0f};
            const D3D12_RECT sc{0, 0, LONG(m_width), LONG(m_height)};
            m_list->RSSetViewports(1, &vp);
            m_list->RSSetScissorRects(1, &sc);
            m_list->SetPipelineState(m_overlay_blit.Get());
            m_list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            SetConstants(Rhi::ConstantBlock::Shared, &constants, sizeof(constants));
            m_list->DrawInstanced(3, 1, 0, 0);
            m_overlay_drawn = true;
        }

        bool CreateBlitPipeline()
        {
            std::vector<uint8_t> vs, ps;
            std::string error;
            if (!Rhi::CompileD3D12Shader(std::string(kBlitCommon) + kBlitVertex, false, vs, error) ||
                !Rhi::CompileD3D12Shader(std::string(kBlitCommon) + (m_hdr ? std::string(kPq) + kBlitPixelHdr : std::string(kBlitPixel)), true, ps, error))
            {
                LOG_GPU(ERROR, "D3D12: present shader compilation failed: %s", error.c_str());
                return false;
            }
            Rhi::PipelineDesc pd;
            pd.vertex_shader = &vs;
            pd.pixel_shader = &ps;
            pd.color_format = m_hdr ? Rhi::Format::R10G10B10A2_UNORM : Rhi::Format::R8G8B8A8_UNORM;
            auto pipeline = CreatePipeline(pd);
            if (pipeline == nullptr)
                return false;
            m_blit = static_cast<D3D12Pipeline&>(*pipeline).state;
            // Frame generation's UI colour and alpha (RecordFrameGeneration): the HUD drawn as
            // the picture is, premultiplied by its mask, then the overlay blended over it with
            // the alpha kept (premultiplied: a + dst.a (1 - a)).
            std::vector<uint8_t> ui_ps, overlay_ps;
            const std::string present_pixel = m_hdr ? std::string(kPq) + kBlitPixelHdr : std::string(kBlitPixel);
            if (!Rhi::CompileD3D12Shader(std::string(kBlitCommon) + "#define main PresentMain\n" + present_pixel + "#undef main\n" + kUiPixel,
                                         true, ui_ps, error) ||
                !Rhi::CompileD3D12Shader(std::string(kBlitCommon) + (m_hdr ? std::string(kPq) + kOverlayPixelHdr : std::string(kOverlayPixel)),
                                         true, overlay_ps, error))
            {
                LOG_GPU(ERROR, "D3D12: frame generation UI shader compilation failed: %s", error.c_str());
                return false;
            }
            pd.pixel_shader = &ui_ps;
            pd.color_format = kFrameGenUiFormat;
            auto ui = CreatePipeline(pd);
            pd.pixel_shader = &overlay_ps;
            pd.blend = true;
            pd.src = Rhi::BlendFactor::SrcAlpha;
            pd.dst = Rhi::BlendFactor::InvSrcAlpha;
            pd.src_alpha = Rhi::BlendFactor::One;
            pd.dst_alpha = Rhi::BlendFactor::InvSrcAlpha;
            auto ui_overlay = CreatePipeline(pd);
            if (ui == nullptr || ui_overlay == nullptr)
                return false;
            m_ui_blit = static_cast<D3D12Pipeline&>(*ui).state;
            m_ui_overlay_blit = static_cast<D3D12Pipeline&>(*ui_overlay).state;
            return true;
        }

    public:
        // Before Init: the HDR request (DeviceDesc::hdr, peak_nits, paper_white_nits).
        void RequestHdr(bool hdr, float peak_nits, float paper_white_nits)
        {
            m_hdr_requested = hdr;
            m_peak_requested = m_peak = peak_nits;
            m_paper_white_requested = m_paper_white = paper_white_nits; // 0: Windows' SDR content brightness (ChooseOutputFormat)
        }

        // The window's display, between frames: when the window has moved to another display,
        // or a display's mode changed (the DXGI factory is no longer current: Windows HDR turned
        // on or off, a resolution or refresh change), HDR10 or SDR is chosen again
        // (ChooseOutputFormat). On a change the present pipelines, the swap chain's format and
        // colour space, and a frame generation SDK's swap chain follow. HDR off in graphics.ini
        // stays SDR, whatever the display.
        bool CheckOutput() override
        {
            if (!m_hdr_requested || m_open || m_swap_chain == nullptr)
                return false;
            const HMONITOR monitor = MonitorFromWindow(m_hwnd, MONITOR_DEFAULTTONEAREST);
            if (monitor == m_monitor && m_output_factory != nullptr && m_output_factory->IsCurrent())
                return false;
            const bool was_hdr = m_hdr;
            const float paper_white = m_paper_white, peak = m_peak;
            const DXGI_FORMAT was_format = m_back_format;
            ChooseOutputFormat();
            if (m_hdr == was_hdr)
            {
                if (!m_hdr || (paper_white == m_paper_white && peak == m_peak))
                    return false;
                SetHdrMetadata(); // another HDR display: its levels
                LOG_GPU(INFO, "D3D12: HDR levels for this display: paper white %.0f nits, peak %.0f nits", double(m_paper_white),
                        double(m_peak));
                return true;
            }
            LOG_GPU(INFO, "D3D12: the window's display is now %s: output switches from %s to %s", m_hdr ? "in HDR mode" : "SDR",
                    was_hdr ? "HDR10" : "SDR", m_hdr ? "HDR10" : "SDR");
            if (!ApplyOutputFormat())
            {
                LOG_GPU(ERROR, "D3D12: the swap chain could not change to %s; it stays %s", m_hdr ? "HDR10" : "SDR",
                        was_hdr ? "HDR10" : "SDR");
                m_hdr = was_hdr;
                m_back_format = was_format;
                ApplyOutputFormat();
            }
            return true;
        }

    private:
        // The output format chosen (m_hdr, m_back_format) put into use, between frames: the
        // present pipelines compiled for it, then the swap chain: the frame generation SDK's
        // made again (as for a resize), or the plain one's buffers in the new format with the
        // matching colour space. False if the swap chain refused.
        bool ApplyOutputFormat()
        {
            WaitIdle();
            if (!CreateBlitPipeline() || !CreateOverlayPipeline())
                return false;
            if (m_framegen != nullptr)
            {
                const Rhi::FrameGenKind kind = m_fg_kind.load();
                const uint32_t factor = m_fg_factor;
                if (!SetFrameGeneration(Rhi::FrameGenKind::Off, 0))
                    return false;
                SetFrameGeneration(kind, factor); // logged; the plain swap chain if the SDK refuses
            }
            else
            {
                for (auto& b : m_back_buffers)
                    b.Reset();
                if (!Check(m_swap_chain->ResizeBuffers(kBackBufferCount, m_width, m_height, m_back_format, SwapChainFlags()),
                           "ResizeBuffers (output format)") ||
                    !CreateBackBufferViews())
                    return false;
                if (m_hdr)
                    m_hdr_space_set = SetHdrColorSpace();
                else
                {
                    ComPtr<IDXGISwapChain3> sc3 = m_swap_chain;
                    m_hdr_space_set = false;
                    if (FAILED(sc3->SetColorSpace1(DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709)))
                        LOG_GPU(WARN, "D3D12: the swap chain refused the SDR colour space");
                }
            }
            return !m_hdr || m_hdr_space_set;
        }

    public:

    private:
        // HDR10 when requested and the display that holds the window is in HDR mode
        // (IDXGIOutput6 colour space G2084 / P2020, i.e. Windows HDR on). Paper white 0 = the
        // SDR content brightness set in Windows for that display (so the game's white matches
        // the desktop's; 200 if unreadable). Peak 0 = the display's reported MaxLuminance, at
        // most kAutoPeakRatio x paper white: the picture is SDR-mastered, and expanding its
        // whites (text, title cards, lamps) much further is glaring rather than detailed.
        // Logs the choice.
        void ChooseOutputFormat()
        {
            m_hdr = false;
            m_back_format = kBackBufferFormat;
            if (!m_hdr_requested)
                return;
            const HMONITOR monitor = MonitorFromWindow(m_hwnd, MONITOR_DEFAULTTONEAREST);
            m_monitor = monitor;
            // A native factory of its own (not Streamline's proxy), made again once it is no
            // longer current: a factory's outputs keep the modes they had when it was made.
            if (m_output_factory == nullptr || !m_output_factory->IsCurrent())
            {
                m_output_factory.Reset();
                if (FAILED(CreateDXGIFactory2(0, IID_PPV_ARGS(&m_output_factory))))
                {
                    LOG_GPU(WARN, "D3D12: CreateDXGIFactory2 for the display query failed; presenting SDR");
                    return;
                }
            }
            ComPtr<IDXGIAdapter1> adapter;
            for (UINT a = 0; m_output_factory->EnumAdapters1(a, &adapter) != DXGI_ERROR_NOT_FOUND; a++)
            {
                ComPtr<IDXGIOutput> output;
                for (UINT o = 0; adapter->EnumOutputs(o, &output) != DXGI_ERROR_NOT_FOUND; o++)
                {
                    ComPtr<IDXGIOutput6> output6;
                    DXGI_OUTPUT_DESC1 desc{};
                    if (FAILED(output.As(&output6)) || FAILED(output6->GetDesc1(&desc)) || desc.Monitor != monitor)
                        continue;
                    const bool hdr_mode = desc.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
                    LOG_GPU(INFO, "D3D12: display %ls: %s, %.0f nits peak, %.0f nits full-frame", desc.DeviceName,
                            hdr_mode ? "HDR mode" : "SDR mode (Windows HDR off)", double(desc.MaxLuminance),
                            double(desc.MaxFullFrameLuminance));
                    if (!hdr_mode)
                    {
                        LOG_GPU(WARN, "D3D12: HDR requested but the display is not in HDR mode; presenting SDR");
                        return;
                    }
                    const float windows = Rhi::SdrWhiteLevelNits(desc.DeviceName);
                    m_auto_paper_white = windows >= 80.0f ? windows : 200.0f;
                    m_display_peak = desc.MaxLuminance > 0.0f ? desc.MaxLuminance : 1000.0f;
                    if (m_paper_white_requested <= 0.0f)
                        LOG_GPU(INFO, "D3D12: paper white auto: %.0f nits (%s)", double(m_auto_paper_white),
                                windows >= 80.0f ? "Windows SDR content brightness" : "SDR content brightness unknown; default");
                    ResolveHdrLevels(m_paper_white_requested, m_peak_requested);
                    if (m_peak_requested <= 0.0f)
                        LOG_GPU(INFO, "D3D12: peak brightness auto: %.0f nits (display %.0f, at most %.0fx paper white)",
                                double(m_peak), double(m_display_peak), double(kAutoPeakRatio));
                    m_hdr = true;
                    m_back_format = DXGI_FORMAT_R10G10B10A2_UNORM;
                    return;
                }
            }
            LOG_GPU(WARN, "D3D12: HDR requested but the window's display was not found; presenting SDR");
        }

        // The levels in use from the requested ones (0 = automatic, see ChooseOutputFormat).
        void ResolveHdrLevels(float paper_white, float peak)
        {
            m_peak_requested = peak;
            m_paper_white_requested = paper_white;
            m_paper_white = paper_white > 0.0f ? paper_white : m_auto_paper_white;
            m_peak = peak > 0.0f ? peak : std::min(m_display_peak, kAutoPeakRatio * m_paper_white);
            m_peak = std::max(m_peak, m_paper_white);
        }

    public:
        HdrState Hdr() const override
        {
            return {m_hdr, m_paper_white, m_peak, m_display_peak, m_auto_paper_white};
        }

        void SetHdrLevels(float paper_white_nits, float peak_nits, float black) override
        {
            m_hdr_black = std::clamp(black, -0.2f, 0.2f);
            if (!m_hdr)
            {
                // Kept for when the window reaches an HDR display (CheckOutput).
                m_paper_white_requested = paper_white_nits;
                m_peak_requested = peak_nits;
                return;
            }
            const float pw = m_paper_white, peak = m_peak;
            ResolveHdrLevels(paper_white_nits, peak_nits);
            if (pw != m_paper_white || peak != m_peak)
                SetHdrMetadata();
            LOG_GPU(INFO, "D3D12: HDR levels: paper white %.0f nits, peak %.0f nits, black point %+.3f", double(m_paper_white),
                    double(m_peak), double(m_hdr_black));
        }

        void SetHdrTestPattern(bool on) override
        {
            m_test_pattern = on;
        }

    private:
        // HDR10 mastering metadata: Rec.2020 primaries, D65 white (units of 0.00002), luminance
        // in nits (max) and 0.0001 nits (min); content light levels from the peak and paper white.
        void SetHdrMetadata()
        {
            ComPtr<IDXGISwapChain4> sc4;
            if (FAILED(m_swap_chain.As(&sc4)))
                return;
            DXGI_HDR_METADATA_HDR10 md{};
            md.RedPrimary[0] = 35400, md.RedPrimary[1] = 14600;
            md.GreenPrimary[0] = 8500, md.GreenPrimary[1] = 39850;
            md.BluePrimary[0] = 6550, md.BluePrimary[1] = 2300;
            md.WhitePoint[0] = 15635, md.WhitePoint[1] = 16450;
            md.MaxMasteringLuminance = UINT(m_peak);
            md.MinMasteringLuminance = 1; // 0.0001 nits
            md.MaxContentLightLevel = UINT16(std::min(m_peak, 10000.0f));
            md.MaxFrameAverageLightLevel = UINT16(std::min(m_paper_white, 10000.0f));
            sc4->SetHDRMetaData(DXGI_HDR_METADATA_TYPE_HDR10, sizeof(md), &md);
            m_metadata = md;
        }

        bool SetHdrColorSpace()
        {
            ComPtr<IDXGISwapChain4> sc4;
            UINT support = 0;
            if (FAILED(m_swap_chain.As(&sc4)) ||
                FAILED(sc4->CheckColorSpaceSupport(DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020, &support)) ||
                (support & DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT) == 0 ||
                FAILED(sc4->SetColorSpace1(DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020)))
            {
                LOG_GPU(WARN, "D3D12: the swap chain does not accept the HDR10 colour space; presenting SDR");
                return false;
            }
            SetHdrMetadata();
            const DXGI_HDR_METADATA_HDR10& md = m_metadata;
            LOG_GPU(INFO,
                    "D3D12: HDR10 output: colour space G2084/P2020 (ST.2084, Rec.2020), format R10G10B10A2_UNORM, paper "
                    "white %.0f nits, peak %.0f nits; metadata MaxMasteringLuminance %u, MaxCLL %u, MaxFALL %u",
                    double(m_paper_white), double(m_peak), md.MaxMasteringLuminance, unsigned(md.MaxContentLightLevel),
                    unsigned(md.MaxFrameAverageLightLevel));
            return true;
        }

        void WaitForFence(uint64_t value)
        {
            if (value == 0 || m_fence->GetCompletedValue() >= value)
                return;
            m_fence->SetEventOnCompletion(value, m_fence_event);
            WaitForSingleObject(m_fence_event, INFINITE);
        }

        void WaitIdle()
        {
            if (m_queue == nullptr || m_fence == nullptr)
                return;
            m_queue->Signal(m_fence.Get(), ++m_fence_counter);
            WaitForFence(m_fence_counter);
        }

        HWND m_hwnd = nullptr;
        bool m_hdr_requested = false, m_hdr = false;
        float m_peak = 0.0f, m_paper_white = 200.0f;
        float m_peak_requested = 0.0f, m_paper_white_requested = 0.0f; // 0 = automatic
        HMONITOR m_monitor = nullptr;                                  // the window's display (CheckOutput)
        ComPtr<IDXGIFactory2> m_output_factory;                        // native, for the display query
        float m_auto_paper_white = 200.0f, m_display_peak = 1000.0f;  // ChooseOutputFormat
        float m_hdr_black = 0.0f;                                      // SetHdrLevels
        bool m_test_pattern = false;                                   // SetHdrTestPattern
        DXGI_HDR_METADATA_HDR10 m_metadata{};
        uint32_t m_ramp[4 + 256] = {}; // SetGammaRamp: g_RampSet, g_Ramp (present_shaders.h)
        float m_color[12] = {}; // SetColorMatrix: three rows of four (w of the first = 1 when set)
        DXGI_FORMAT m_back_format = kBackBufferFormat;
        std::string m_capture_path; // --capture-output: written after the next present
        ComPtr<ID3D12Resource> m_capture_buffer;
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT m_capture_footprint{};
        std::filesystem::path m_cache_dir;          // empty: no disk cache
        ComPtr<ID3D12PipelineLibrary> m_library;
        std::vector<uint8_t> m_library_blob;       // backs m_library while it lives
        bool m_library_dirty = false;
        uint32_t m_library_hits = 0, m_library_misses = 0, m_frames_since_save = 0, m_prebuilt_hits = 0;
        double m_compute_work_ms = 0; // TakeComputeWork
        uint32_t m_compute_work_count = 0;
        std::mutex m_library_mutex;                 // m_library calls and the manifest (render thread vs prebuild)
        std::unordered_set<uint64_t> m_manifest_names;
        std::vector<ManifestEntry> m_manifest_entries;
        ShaderBlobs m_manifest_shaders;
        bool m_manifest_dirty = false;
        std::mutex m_prebuilt_mutex;                // m_prebuilt and m_dxil
        std::unordered_map<uint64_t, ComPtr<ID3D12PipelineState>> m_prebuilt; // library name -> pipeline, taken on first use
        std::unordered_map<std::string, std::vector<uint8_t>> m_dxil;         // "<hash>_vs.dxil" -> DXIL, taken on first use
        // Compute pipelines in the library (compute.manifest; ComputeState). m_compute_* with
        // m_library_mutex held; m_fixed_roots with m_prebuilt_mutex.
        std::unordered_set<uint64_t> m_compute_names;
        std::vector<ComputeEntry> m_compute_entries;
        ShaderBlobs m_compute_blobs; // compute DXIL and root signatures, by XXH3
        bool m_compute_dirty = false;
        uint64_t m_compute_root_hash = 0; // XXH3 of m_compute_root's serialized form
        std::shared_ptr<const std::vector<uint8_t>> m_compute_root_blob;
        std::unordered_map<uint64_t, ComPtr<ID3D12RootSignature>> m_fixed_roots; // fixed-binding roots, by XXH3 of their blob
        std::thread m_prebuild;
        std::atomic<bool> m_prebuild_stop{false};
        ComPtr<IDXGIFactory6> m_factory;
        ComPtr<ID3D12Device> m_device;
        ComPtr<ID3D12InfoQueue> m_info_queue;
        std::mutex m_debug_message_mutex;
        std::unordered_map<int, uint64_t> m_debug_message_counts; // by D3D12_MESSAGE_ID
        ComPtr<ID3D12CommandQueue> m_queue;
        ComPtr<IDXGISwapChain3> m_swap_chain;
        bool m_tearing = false; // DXGI_FEATURE_PRESENT_ALLOW_TEARING
        int m_logged_present_mode = 0; // EndFrame's last logged mode: 1 VSync, 2 tearing, 3 neither
        std::array<ComPtr<ID3D12Resource>, kBackBufferCount> m_back_buffers;
        ComPtr<ID3D12DescriptorHeap> m_rtv_heap, m_dsv_heap, m_srv_heap, m_sampler_heap;
        uint32_t m_dsv_size = 0, m_dsv_next = 0;
        uint32_t m_rtv_size = 0, m_srv_size = 0, m_sampler_size = 0;
        uint32_t m_rtv_next = 0, m_srv_next = 0;
        std::vector<std::pair<Rhi::SamplerDesc, uint32_t>> m_samplers;
        ComPtr<ID3D12RootSignature> m_root_signature;
        // Ray tracing (InitRayTracing): DXR 1.1 interfaces, the compute root signature, the bound
        // stream-output buffer (SetStreamOutput).
        ComPtr<ID3D12Device5> m_device5;
        ComPtr<ID3D12Device16> m_device16; // CheckFeatureSupport1, where the runtime has it

        // CheckFeatureSupport through ID3D12Device16::CheckFeatureSupport1 with the Agility SDK
        // version (the debug layer marks the old call superseded, ID 989, and the new one
        // reports no capability newer than that version). Without it, or if the runtime
        // refuses the version (Windows's own runtime), the old call.
        HRESULT CheckFeature(D3D12_FEATURE feature, void* data, UINT size)
        {
            if (m_device16 == nullptr && !m_device16_checked)
            {
                m_device16_checked = true;
                m_device.As(&m_device16);
                LOG_GPU(INFO, "D3D12: feature checks through %s", m_device16 ? "CheckFeatureSupport1 (Agility SDK version)" : "CheckFeatureSupport");
            }
            if (m_device16 != nullptr)
            {
                const HRESULT hr = m_device16->CheckFeatureSupport1(feature, data, size, D3D12_SDK_VERSION);
                if (SUCCEEDED(hr) || hr != E_INVALIDARG)
                    return hr;
            }
            return m_device->CheckFeatureSupport(feature, data, size);
        }
        bool m_device16_checked = false;
        ComPtr<ID3D12GraphicsCommandList4> m_list4;
        ComPtr<ID3D12RootSignature> m_compute_root;
        // D3D12_PIPELINE_STATE_FLAG_RAYQUERY_ALLOW_OPACITY_MICROMAPS_ON_PRE_SM69_SHADERS while
        // opacity micromaps are on (QueryCapabilities), on every pipeline that can trace.
        D3D12_PIPELINE_STATE_FLAGS m_pso_flags = D3D12_PIPELINE_STATE_FLAG_NONE;
        ComPtr<ID3D12Resource> m_null_uav_buffer; // u6 when a dispatch has no buffer output
        // The four whole-triangle opacity micromaps (BuildOpacityStates), and its source data.
        D3D12AccelerationStructure m_opacity_states;
        std::unique_ptr<Rhi::Buffer> m_opacity_source;
        bool m_opacity_built = false, m_opacity_failed = false;
        D3D12Buffer* m_stream_output = nullptr;
        // RequestRead / FetchRead: copies on their way back.
        struct PendingRead
        {
            uint64_t ticket = 0, fence_value = 0;
            ComPtr<ID3D12Resource> buffer;
            D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
            uint32_t row_bytes = 0, rows = 0;
        };
        std::vector<PendingRead> m_reads;
        std::vector<ComPtr<ID3D12Resource>> m_read_pool; // readback buffers of fetched reads
        uint64_t m_next_read = 1;
        ComPtr<ID3D12PipelineState> m_blit;
        std::unique_ptr<Rhi::Texture> m_black;
        uint32_t m_linear_clamp = 0;
        ComPtr<ID3D12GraphicsCommandList> m_list;
        ComPtr<ID3D12Fence> m_fence;
        HANDLE m_fence_event = nullptr;
        std::shared_ptr<D3D12Device*> m_self = std::make_shared<D3D12Device*>(this); // textures' owner link
        // CreatePooledBuffer. The heaps come first: they outlive the resources placed in them.
        static constexpr uint32_t kPoolUnit = 64 * 1024, kPoolHeap = 32u << 20;
        static constexpr int32_t kPoolClasses = 7; // 64 KB to 4 MB
        std::vector<ComPtr<ID3D12Heap>> m_pool_heaps;
        uint64_t m_pool_used = 0; // of the last heap
        std::vector<ComPtr<ID3D12Resource>> m_pool_free[kPoolClasses];
        std::mutex m_retired_mutex;
        std::deque<Retired> m_retired;                       // destroyed textures the GPU may still use
        std::vector<int32_t> m_free_srv, m_free_rtv, m_free_dsv; // their descriptor slots, free again
        ComPtr<ID3D12QueryHeap> m_timestamps;
        ComPtr<ID3D12Resource> m_timestamp_readback;
        // Counting draws (CountPixels).
        ComPtr<ID3D12QueryHeap> m_counts;
        ComPtr<ID3D12Resource> m_count_readback;
        std::optional<uint64_t> m_count_next;
        std::unordered_map<uint64_t, uint64_t> m_counted; // of the newest finished frame
        double m_ms_per_tick = 0.0;
        std::atomic<float> m_gpu_frame_ms{0.0f};
        // Frame pacing (LatencySleep): the swap chain's frame-latency waitable object, presents
        // made (GPU thread) and waits on it (game thread).
        std::atomic<HANDLE> m_present_slot{nullptr};
        std::vector<HANDLE> m_old_present_slots; // replaced by MakeSwapChain; closed with the device
        bool m_hdr_space_set = false;
        // Frame generation (SetFrameGeneration): the SDK, guarded by m_fg_mutex where the game
        // thread reaches it (LatencySleep, MarkLatency); swapped on the GPU thread between frames.
        std::unique_ptr<Rhi::D3D12::FrameGenBackend> m_framegen;
        std::mutex m_fg_mutex;
        std::atomic<Rhi::FrameGenKind> m_fg_kind{Rhi::FrameGenKind::Off}; // read by the game thread too
        uint32_t m_fg_factor = 0;
        uint32_t m_fg_max[3] = {}; // FSR, XeSS, DLSS
        Rhi::FrameGenInputs m_fg_inputs{};
        bool m_fg_inputs_set = false;
        std::unique_ptr<Rhi::Texture> m_fg_hudless;
        uint64_t m_fg_present_id = 0, m_fg_frame_id = 0;
        struct FrameGenCounters
        {
            uint64_t rendered = 0, latency_n = 0, last_present_count = 0;
            uint64_t displayed_before = 0; // shown by swap chains released since the last statistics
            double present_sum = 0, latency_sum = 0;
        } m_fg_stats;
        std::array<std::pair<uint64_t, std::chrono::steady_clock::time_point>, 16> m_sim_start{};
        std::atomic<uint64_t> m_presents{0};
        uint64_t m_slot_waits = 0;
        bool m_slot_timeout_logged = false;
        Rhi::D3D12::RadianceCacheBackend* m_radiance_backend = nullptr; // the live NRC cache's, if any
        int m_marker_depth = 0;              // debug markers open in the command list
        std::unordered_set<std::string> m_unmarked; // work already logged as outside a marker (CheckMarked)
        const bool m_census = CensusWanted();      // the GPU marker log (Census)
        uint64_t m_census_frames = 0, m_census_outside = 0;
        std::map<std::string, uint64_t> m_census_counts;
        std::set<std::string> m_census_names, m_census_outside_kinds;
        std::string m_census_last = "the frame's start"; // the last outermost marker opened
        UINT SwapChainFlags() const
        {
            return DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT | (m_tearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0);
        }
        std::array<Frame, kFramesInFlight> m_frames;
        uint32_t m_frame_slot = 0;
        uint64_t m_fence_counter = 0;
        bool m_open = false;
        // Ray-traced reflections from the scene's pixel shaders (RasterRayQueries,
        // SetRasterRayBindings): the frame's bindings, 0 where unset.
        bool m_ray_query_shaders = false;
        struct
        {
            D3D12_GPU_VIRTUAL_ADDRESS scene = 0, buffers[2] = {}, constants = 0;
        } m_raster_ray;
        bool m_ring_full_logged = false;
        D3D12Texture* m_current_rt = nullptr;
        D3D12Texture* m_current_rt2 = nullptr; // SetRenderTargets' second target
        D3D12Texture* m_current_depth = nullptr;
        D3D12Pipeline* m_current_pipeline = nullptr;
        // What the command list has bound for draws, so that a draw sets only what differs. Reset
        // (= {}) wherever something else sets list state: a new list, the root state, compute
        // passes, SDKs, Dear ImGui, the blits.
        struct Bound
        {
            bool targets = false, area = false;
            D3D12_CPU_DESCRIPTOR_HANDLE rtvs[2]{}, dsv{};
            D3D12_VIEWPORT viewport{};
            D3D12_RECT scissor{};
            int32_t stencil_ref = -1;
            ID3D12PipelineState* pipeline = nullptr;
            D3D12_PRIMITIVE_TOPOLOGY topology = D3D_PRIMITIVE_TOPOLOGY_UNDEFINED;
            D3D12_VERTEX_BUFFER_VIEW vertex_buffers[16]{};
            D3D12_INDEX_BUFFER_VIEW index_buffer{};
            uint32_t constant_bytes[4]{}; // 0: none; the bytes are in m_kept_constants
        } m_bound;
        alignas(64) uint8_t m_kept_constants[4][4096]{};
        std::vector<D3D12Texture*> m_pending_srv;
        D3D12_VIEWPORT m_viewport{};
        D3D12_RECT m_scissor{};
        uint8_t m_stencil_ref = 0;
        uint32_t m_width = 0, m_height = 0;
        std::string m_adapter_name;
        Dlss5Slot::Contents m_dlss5;  // the DLSS 5 slot's folder (dlss5_slot.h)
        std::wstring m_dlss5_folder;  // given to Streamline when the slot's gates passed
        UINT m_vendor_id = 0;
        Rhi::RenderCaps m_caps; // QueryCapabilities
        // Overlay (Dear ImGui).
        bool m_overlay_ready = false;
        uint32_t m_overlay_views = 0; // bit n: view kShaderViewCount - kOverlayViewCount + n in use
        uint32_t m_fixed_views_used = 0; // this frame's, from kFixedViewBase + m_frame_slot * kFixedViewCount
        bool m_fixed_views_full = false;
        ImDrawData* m_overlay_data = nullptr;
        std::unique_ptr<Rhi::Texture> m_overlay_target;
        ComPtr<ID3D12PipelineState> m_overlay_blit;
        ComPtr<ID3D12PipelineState> m_ui_blit, m_ui_overlay_blit; // frame generation's UI colour and alpha
        std::unique_ptr<Rhi::Texture> m_fg_ui;
        bool m_overlay_drawn = false; // this frame's overlay is in m_overlay_target
        ComPtr<IDXGIAdapter3> m_adapter3; // video memory queries
        std::atomic<uint64_t> m_latency_frame{0}; // the frame of the last RenderSubmitEnd: the one presented next
        std::unique_ptr<Rhi::D3D12::AntiLag> m_antilag; // AMD Anti-Lag 2, on AMD GPUs whose driver has it
        // NVIDIA Streamline, when loaded (declared last: destroyed explicitly in ~D3D12Device);
        // m_sl_device is its proxy of m_device, used only to create m_queue.
        ComPtr<ID3D12Device> m_sl_device;
        std::unique_ptr<Rhi::D3D12::Streamline> m_streamline;
    };
}

D3D12Texture::~D3D12Texture()
{
    if (const auto device = owner.lock())
        (*device)->ReleaseTexture(*this);
}

// Frames recorded or in flight may still use a destroyed buffer or acceleration structure (the
// ray tracing scene drops structures and grows buffers while frames are in flight).
D3D12Buffer::~D3D12Buffer()
{
    if (const auto device = owner.lock())
    {
        if ((*device)->IsStreamOutput(*this))
            (*device)->SetStreamOutputNone();
        (*device)->RetireResource(std::move(resource), pool_class);
    }
}

D3D12Pipeline::~D3D12Pipeline()
{
    if (const auto device = owner.lock())
        (*device)->RetirePipeline(std::move(state));
}

D3D12ComputePipeline::~D3D12ComputePipeline()
{
    if (const auto device = owner.lock())
        (*device)->RetirePipeline(std::move(state), std::move(root));
}

D3D12AccelerationStructure::~D3D12AccelerationStructure()
{
    if (const auto device = owner.lock())
    {
        (*device)->RetireResource(std::move(buffer));
        (*device)->RetireResource(std::move(scratch));
    }
}

std::unique_ptr<Rhi::Device> Rhi::CreateD3D12Device(const DeviceDesc& desc)
{
    auto device = std::make_unique<D3D12Device>();
    device->RequestHdr(desc.hdr, desc.peak_nits, desc.paper_white_nits);
    if (!device->Init(desc.window, desc.width, desc.height, desc.validation || desc.gpu_based_validation,
                      desc.gpu_based_validation, desc.streamline))
        return nullptr;
    device->OpenDiskCache(desc.cache_dir);
    return device;
}

bool Rhi::CompileD3D12PresentShaders(std::string& error)
{
    std::vector<uint8_t> bytecode;
    return Rhi::CompileD3D12Shader(std::string(kBlitCommon) + kBlitVertex, false, bytecode, error) &&
           Rhi::CompileD3D12Shader(std::string(kBlitCommon) + kBlitPixel, true, bytecode, error) &&
           Rhi::CompileD3D12Shader(std::string(kBlitCommon) + kPq + kBlitPixelHdr, true, bytecode, error) &&
           Rhi::CompileD3D12Shader(std::string(kBlitCommon) + kOverlayPixel, true, bytecode, error) &&
           Rhi::CompileD3D12Shader(std::string(kBlitCommon) + kPq + kOverlayPixelHdr, true, bytecode, error) &&
           Rhi::CompileD3D12Shader(std::string(kBlitCommon) + "#define main PresentMain\n" + kBlitPixel + "#undef main\n" + kUiPixel, true,
                                   bytecode, error) &&
           Rhi::CompileD3D12Shader(std::string(kBlitCommon) + "#define main PresentMain\n" + kPq + kBlitPixelHdr + "#undef main\n" + kUiPixel,
                                   true, bytecode, error);
}
