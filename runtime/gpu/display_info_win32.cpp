// Windows display queries for the RHI backends (display_info.h). Kept in their own file because
// they need wingdi.h (DisplayConfig), and the backends build with NOGDI (wingdi.h's ERROR
// collides with LogSeverity::ERROR).

#include "display_info.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <cstdint>
#include <cwchar>
#include <mutex>
#include <vector>

namespace Rhi
{
    DisplayHdrInfo QueryWindowDisplay(void* hwnd)
    {
        using Microsoft::WRL::ComPtr;
        DisplayHdrInfo info;
        const HMONITOR monitor = MonitorFromWindow(static_cast<HWND>(hwnd), MONITOR_DEFAULTTOPRIMARY);
        ComPtr<IDXGIFactory1> factory;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))))
            return info;
        ComPtr<IDXGIAdapter1> adapter;
        for (UINT a = 0; factory->EnumAdapters1(a, &adapter) != DXGI_ERROR_NOT_FOUND; a++)
        {
            ComPtr<IDXGIOutput> output;
            for (UINT o = 0; adapter->EnumOutputs(o, &output) != DXGI_ERROR_NOT_FOUND; o++)
            {
                ComPtr<IDXGIOutput6> output6;
                DXGI_OUTPUT_DESC1 desc{};
                if (FAILED(output.As(&output6)) || FAILED(output6->GetDesc1(&desc)) || desc.Monitor != monitor)
                    continue;
                info.found = true;
                info.hdr_mode = desc.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
                info.max_nits = desc.MaxLuminance;
                info.max_full_frame_nits = desc.MaxFullFrameLuminance;
                info.gdi_name = desc.DeviceName;
                for (const wchar_t* c = desc.DeviceName; *c != 0; ++c)
                    info.name += *c < 128 ? char(*c) : '?';
                return info;
            }
        }
        return info;
    }

    uint64_t WindowDisplayKey(void* hwnd)
    {
        // A DXGI factory stops being current when the system's displays change (IsCurrent); a
        // new one is made then and the generation counts the changes.
        using Microsoft::WRL::ComPtr;
        static std::mutex mutex;
        static ComPtr<IDXGIFactory1> factory;
        static uint64_t generation = 0;
        std::lock_guard lock(mutex);
        if (factory == nullptr || !factory->IsCurrent())
        {
            factory.Reset();
            if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))))
                factory.Reset();
            generation++;
        }
        const HMONITOR monitor = MonitorFromWindow(static_cast<HWND>(hwnd), MONITOR_DEFAULTTOPRIMARY);
        return (uint64_t(reinterpret_cast<uintptr_t>(monitor)) * 0x9E3779B97F4A7C15ull) ^ generation;
    }

    float SdrWhiteLevelNits(const wchar_t* gdi_name)
    {
        UINT32 path_count = 0, mode_count = 0;
        if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &path_count, &mode_count) != ERROR_SUCCESS)
            return 0.0f;
        std::vector<DISPLAYCONFIG_PATH_INFO> paths(path_count);
        std::vector<DISPLAYCONFIG_MODE_INFO> modes(mode_count);
        if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &path_count, paths.data(), &mode_count, modes.data(), nullptr) != ERROR_SUCCESS)
            return 0.0f;
        for (UINT32 i = 0; i < path_count; i++)
        {
            DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
            source.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
            source.header.size = sizeof(source);
            source.header.adapterId = paths[i].sourceInfo.adapterId;
            source.header.id = paths[i].sourceInfo.id;
            if (DisplayConfigGetDeviceInfo(&source.header) != ERROR_SUCCESS || wcscmp(source.viewGdiDeviceName, gdi_name) != 0)
                continue;
            DISPLAYCONFIG_SDR_WHITE_LEVEL white{};
            white.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SDR_WHITE_LEVEL;
            white.header.size = sizeof(white);
            white.header.adapterId = paths[i].targetInfo.adapterId;
            white.header.id = paths[i].targetInfo.id;
            if (DisplayConfigGetDeviceInfo(&white.header) != ERROR_SUCCESS)
                return 0.0f;
            return float(white.SDRWhiteLevel) * 80.0f / 1000.0f; // documented unit: 1000 = 80 nits
        }
        return 0.0f;
    }
}
