#pragma once
// Windows display queries shared by the RHI backends (display_info_win32.cpp): the HDR state of
// the display that holds the window, and Windows' SDR content brightness. They are OS display
// queries (DXGI outputs and DisplayConfig), not graphics API calls, so both backends use them.

#include <cstdint>
#include <string>

namespace Rhi
{
    struct DisplayHdrInfo
    {
        bool found = false;    // the window's display was found among the adapters' outputs
        bool hdr_mode = false; // Windows HDR on for it (colour space G2084 / P2020)
        float max_nits = 0.0f, max_full_frame_nits = 0.0f; // as the display reports them
        std::string name;      // GDI name, e.g. \\.\DISPLAY1
        std::wstring gdi_name; // the same, for SdrWhiteLevelNits
    };

    // The display that holds the window (its largest part; the primary display if none).
    DisplayHdrInfo QueryWindowDisplay(void* hwnd);

    // Cheap, for each frame: a value that changes when the window moves to another display or
    // any display's mode changes (Windows HDR turned on or off, resolution, refresh), so that a
    // backend knows when to call QueryWindowDisplay again. 0 where there is no display query.
    uint64_t WindowDisplayKey(void* hwnd);

    // The "SDR content brightness" Windows uses for SDR apps on an HDR display (Settings >
    // Display > HDR), in nits, for the display with this GDI name (DXGI_OUTPUT_DESC1::DeviceName,
    // e.g. \\.\DISPLAY1). 0 if it cannot be read.
    float SdrWhiteLevelNits(const wchar_t* gdi_name);
}
