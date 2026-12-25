#pragma once
// NVIDIA Streamline in the Vulkan backend (Phase 6 milestone 5): DLSS Super Resolution, DLSS Ray
// Reconstruction, Reflex and PC Latency markers, as d3d12_streamline.h is for D3D12, from the
// same pinned Streamline v2.14.16 release (tools/fetch_sdks.py; docs/third-party-licenses.md).
//
// Manual hooking, the Vulkan way of Streamline's ProgrammingGuideManualHooking.md: sl.interposer.dll
// (signature verified) is initialised before the instance, and the backend's Vulkan functions
// are then loaded through the interposer's vkGetInstanceProcAddr (volkInitializeCustom). That
// returns vulkan-1.dll's functions except those Streamline intercepts (instance and device
// creation, which add what its features need and tell it the device; the swap chain's functions
// and vkQueuePresentKHR, which drive its per-frame work). Only on Windows with an NVIDIA GPU.

#include "vulkan_upscalers.h"

#include <cstdint>
#include <memory>

namespace Rhi::Vulkan
{
    class Streamline
    {
    public:
        // Before the instance: loads and initialises Streamline for Vulkan. nullptr when the
        // build has no Streamline, the DLLs are missing or unsigned, or slInit fails (logged).
        static std::unique_ptr<Streamline> Create();
        ~Streamline(); // slShutdown: before the device and instance are destroyed

        // The interposer's vkGetInstanceProcAddr, for volk.
        PFN_vkGetInstanceProcAddr GetInstanceProcAddr() const;

        // After the device was made through the interposer: what this GPU and driver support,
        // and Reflex's functions (logged).
        void DeviceReady(VkPhysicalDevice adapter);

        bool DlssSupported() const { return m_dlss; }
        bool RayReconstructionSupported() const { return m_dlss_rr; }

        bool ReflexAvailable() const { return m_reflex_low_latency; }
        void SetReflexMode(LowLatencyMode mode);
        void Sleep(uint64_t frame);
        void Mark(LatencyMarker marker, uint64_t frame);

        struct State;

    private:
        Streamline() = default;
        std::unique_ptr<State> m_state;
        bool m_dlss = false, m_dlss_rr = false;
        [[maybe_unused]] bool m_reflex = false; // Streamline Vulkan builds only
        [[maybe_unused]] bool m_pcl = false;
        bool m_reflex_low_latency = false;

        friend std::unique_ptr<UpscalerBackend> CreateDlssUpscaler(Streamline* streamline, const UpscalerDesc& desc);
    };

    // DLSS SR, or DLSS RR when desc asks for it and the GPU has it (else SR, logged). nullptr
    // without Streamline or DLSS (logged).
    std::unique_ptr<UpscalerBackend> CreateDlssUpscaler(Streamline* streamline, const UpscalerDesc& desc);
}
