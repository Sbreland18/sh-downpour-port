#pragma once
// Frame generation SDKs inside the D3D12 backend (Rhi::Device::SetFrameGeneration,
// docs/phase4-modern.md "Frame generation"). Each SDK presents through a swap chain of its own
// (FSR's and XeSS's proxy swap chains; DLSS's is Streamline's, d3d12_streamline.cpp), takes the
// rendered frame's depth, motion vectors and HUD-less colour each frame, and paces the
// generated frames between the rendered ones itself. d3d12_device.cpp owns the backend: it
// makes the swap chain through it, records the per-frame inputs into the frame's command list
// right before the present, and calls Shutdown before the swap chain is released.
//
// The UI: every SDK takes the HUD-less colour (the element masks' copy of the frame before the
// HUD, drawn into a back-buffer-sized texture the way the frame is presented) and finds the UI
// as where the presented picture differs from it, so the HUD and the overlay are not warped.
// DLSS also takes the UI's colour and alpha (WantsUi): the HUD from the element masks and the
// overlay, drawn the same way, which it lays over each generated frame.

#include "rhi.h"

#include <cstdint>
#include <memory>
#include <string>

struct ID3D12Device;
struct ID3D12CommandQueue;
struct ID3D12GraphicsCommandList;
struct ID3D12Resource;
struct IDXGIFactory2;
struct IDXGISwapChain1;
struct IDXGISwapChain4;
struct DXGI_SWAP_CHAIN_DESC1;
struct HWND__;

namespace Rhi::D3D12
{
    struct FrameGenSwapChainDesc
    {
        HWND__* hwnd = nullptr;
        const DXGI_SWAP_CHAIN_DESC1* desc = nullptr;
        IDXGIFactory2* factory = nullptr; // a native DXGI factory (not Streamline's proxy)
        ID3D12CommandQueue* queue = nullptr;
    };

    // One rendered frame, recorded right before its present. Resources: depth and motion at
    // render size, HUD-less colour at the back buffer's size and format, all in
    // PIXEL_SHADER_RESOURCE | NON_PIXEL_SHADER_RESOURCE; rect: where the frame is in the back
    // buffer (the rest is black bars). ui (WantsUi only): the UI's colour premultiplied by its
    // alpha, the back buffer's size, DXGI format ui_format, transparent where there is none.
    struct FrameGenFrame
    {
        ID3D12Resource* hudless = nullptr;
        ID3D12Resource* ui = nullptr;
        uint32_t ui_format = 0;
        ID3D12Resource* depth = nullptr;
        ID3D12Resource* motion = nullptr;
        uint32_t rect[4] = {}; // left, top, width, height
        uint32_t back_width = 0, back_height = 0;
        const FrameGenInputs* inputs = nullptr;
    };

    class FrameGenBackend
    {
    public:
        virtual ~FrameGenBackend() = default;
        virtual const std::string& Name() const = 0;
        // Frames shown per rendered one, as the SDK was set up (2 = one generated).
        virtual uint32_t Factor() const = 0;
        // A new factor for the running backend, where the SDK takes one without a new swap chain
        // (true; it applies from the next frame with inputs). False: the device makes a new
        // backend and swap chain instead.
        virtual bool SetFactor(uint32_t factor) { (void)factor; return false; }
        // Whether CreateSwapChain makes the swap chain (FSR, XeSS); else (DLSS) the device makes
        // it as usual, through Streamline's factory proxy.
        virtual bool OwnsSwapChain() const { return true; }
        // Whether Frame takes the UI's colour and alpha (FrameGenFrame::ui).
        virtual bool WantsUi() const { return false; }
        // Makes the swap chain the device presents through (the SDK's). False (logged) if the
        // SDK refuses.
        virtual bool CreateSwapChain(const FrameGenSwapChainDesc& desc, IDXGISwapChain4** out) = 0;
        // Each rendered frame, into its still open command list, before the present: the
        // frame's inputs, or (frame == nullptr) a frame without the 3D scene: generation pauses.
        // present_id: increases by one per present. Restores nothing: the device rebinds its
        // root state afterwards.
        virtual bool Frame(ID3D12GraphicsCommandList* list, const FrameGenFrame* frame, uint64_t present_id) = 0;
        // Right before Present (after the list is submitted).
        virtual void BeforePresent(uint64_t present_id) { (void)present_id; } // VERIFIED_NOOP: SDKs without a present call
        // Frames the SDK presented since the last call (rendered + generated), where it says.
        virtual bool TakeDisplayed(uint64_t& displayed) { (void)displayed; return false; }
        // Teardown: Shutdown (generation off; the SDK waits for its presents in flight), then the
        // device releases its back buffers and the swap chain, then destroys the backend (XeSS
        // destroys its context only once the proxy swap chain has no references left).
        virtual void Shutdown() = 0;
        // Intel XeSS Frame Generation brings its own low-latency SDK (XeLL), used in place of
        // Reflex / Anti-Lag 2; these are its calls (the device's LatencySleep / MarkLatency).
        virtual bool OwnsLatency() const { return false; }
        virtual void LatencySleep(uint64_t frame) { (void)frame; }                   // VERIFIED_NOOP: no XeLL
        virtual void MarkLatency(LatencyMarker marker, uint64_t frame) { (void)marker, (void)frame; } // VERIFIED_NOOP: no XeLL
    };

    // AMD FSR Frame Generation (FSR SDK v2.4.0: amd_fidelityfx_loader_dx12.dll and
    // amd_fidelityfx_framegeneration_dx12.dll next to the executable,
    // d3d12_framegen_fsr.cpp). Max: 2 on every GPU (the SDK generates one frame), 0 without
    // the DLLs or where the loader has no frame generation (error set).
    uint32_t FsrFrameGenMax(ID3D12Device* device, std::string& error);
    std::unique_ptr<FrameGenBackend> CreateFsrFrameGen(ID3D12Device* device, uint32_t factor, uint32_t width, uint32_t height,
                                                       uint32_t render_width, uint32_t render_height, uint32_t back_format,
                                                       bool hdr, std::string& error);

    // Intel XeSS Frame Generation with Xe Low Latency (XeSS SDK v3.0.2: libxess_fg.dll and
    // libxell.dll next to the executable, d3d12_framegen_xess.cpp). Max: 2 on other vendors'
    // GPUs, more on Intel Arc (the SDK says).
    uint32_t XessFrameGenMax(ID3D12Device* device, ID3D12CommandQueue* queue, std::string& error);
    std::unique_ptr<FrameGenBackend> CreateXessFrameGen(ID3D12Device* device, ID3D12CommandQueue* queue, uint32_t factor,
                                                        std::string& error);
}
