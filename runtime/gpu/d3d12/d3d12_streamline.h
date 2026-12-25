#pragma once
// NVIDIA Streamline inside the D3D12 backend (d3d12_streamline.cpp): DLSS Super Resolution and
// Reflex Low Latency with PC Latency markers. Streamline SDK v2.14.16, pinned and fetched by
// tools/fetch_sdks.py into runtime/thirdparty/streamline/ (docs/third-party-licenses.md); built only when CMake finds it
// (DOWNPOUR_HAS_STREAMLINE).
//
// Manual hooking (Streamline's ProgrammingGuideManualHooking.md): the backend keeps native
// D3D12 / DXGI objects everywhere except where Streamline must see the call. The command queue
// is created through Streamline's proxy of the device, and the swap chain through its proxy of
// the factory, so presents, buffer fetches and resizes go through Streamline's swap chain proxy.
// Over-the-air updates are off: only the pinned, NVIDIA-signed DLLs next to the executable run.

#include "d3d12_frame_generation.h"
#include "d3d12_upscalers.h"

#include <cstdint>
#include <memory>
#include <string>

struct ID3D12Device;
struct _LUID;

namespace Rhi::D3D12
{
    class Streamline
    {
    public:
        // On an NVIDIA adapter: checks sl.interposer.dll's signature next to the executable, loads
        // it and initialises Streamline for the device. nullptr when this build has no
        // Streamline, the GPU is not NVIDIA, or anything fails (logged); the backend then runs
        // without it.
        // dlss5_folder: the DLSS 5 slot's folder (dlss5_slot.h) when its gates passed, else empty.
        static std::unique_ptr<Streamline> Create(ID3D12Device* device, uint32_t vendor_id, const _LUID& adapter,
                                                  const std::wstring& dlss5_folder = {});
        // slShutdown. Release every proxy (swap chain, factory, device) first.
        ~Streamline();

        // Replaces *object (an owned reference to an IDXGIFactory or ID3D12Device) with
        // Streamline's proxy of it, which takes over that reference. False (and *object
        // unchanged) on failure.
        bool Upgrade(void** object);
        // The native object behind one of Streamline's proxies (with a reference), or nullptr.
        void* Native(void* proxy);

        bool DlssSupported() const { return m_dlss; }
        bool RayReconstructionSupported() const { return m_dlss_rr; }
        // The DLSS 5 slot: Streamline reported the feature from the player's folder.
        bool Dlss5SlotFeature() const { return m_dlss5_feature; }
        // DLSS Frame Generation: the most frames shown per rendered one (0: unavailable, why).
        uint32_t DlssFrameGenMax(std::string& why) const
        {
            why = m_dlssg_why;
            return m_dlssg_max;
        }

        // Reflex: Low Latency available on this GPU (for the menu; the markers and the sleep
        // are used regardless, as Streamline's Reflex guide asks). Mark and Sleep are thread
        // safe; SetReflexMode must come from the thread that calls Sleep. No-ops when the
        // Reflex / PCL plugins did not load.
        bool ReflexAvailable() const { return m_reflex_low_latency; }
        void SetReflexMode(LowLatencyMode mode);
        void Sleep(uint64_t frame);
        void Mark(LatencyMarker marker, uint64_t frame);
        // Tags the frame's colour without the HUD (kBufferTypeHUDLessColor, valid until the
        // present; element_masks.h), in a readable state, for Streamline's frame features.
        void TagHudLessColour(ID3D12GraphicsCommandList* list, ID3D12Resource* colour, uint64_t frame);

        struct State;

    private:
        Streamline() = default;
        std::unique_ptr<State> m_state;
        bool m_dlss = false, m_dlss_rr = false, m_dlss5_feature = false;
        bool m_reflex = false, m_pcl = false, m_reflex_low_latency = false;
        uint32_t m_dlssg_max = 0;
        std::string m_dlssg_why;

        friend std::unique_ptr<UpscalerBackend> CreateDlssUpscaler(Streamline* streamline, const UpscalerDesc& desc);
        friend std::unique_ptr<FrameGenBackend> CreateDlssFrameGen(Streamline* streamline, uint32_t factor, std::string& error);
    };

    // DLSS Frame Generation through Streamline (GeForce RTX 40 and later; more than one generated
    // frame on an RTX 50). nullptr (error set) where it is unavailable. Loads the sl.dlss_g
    // plugin; the swap chain must be made after this (through the factory proxy) and released
    // before the backend is destroyed, which unloads the plugin again.
    std::unique_ptr<FrameGenBackend> CreateDlssFrameGen(Streamline* streamline, uint32_t factor, std::string& error);

    // DLSS Super Resolution through Streamline (DLAA when render and display sizes are equal).
    // nullptr without Streamline or DLSS support (logged).
    std::unique_ptr<UpscalerBackend> CreateDlssUpscaler(Streamline* streamline, const UpscalerDesc& desc);
}
