// Display queries (display_info.h) where there is no Windows display API (Linux, Steam Deck).
// There is no portable "is this display in HDR mode" query: the compositor decides. A Wayland
// compositor with HDR on (KDE Plasma 6, gamescope on a Steam Deck OLED or an HDR TV) offers the
// window's Vulkan surface an HDR10 format (A2B10G10R10, HDR10_ST2084); without HDR it offers
// none. So the window's display is reported as in HDR mode, and the Vulkan backend's swap chain
// (CreateSwapchain) settles it: HDR10 if the surface offers it, SDR (logged) if not. The peak
// and the SDR white level are unknown (0): the backend's defaults (1000 nits peak, at most
// kAutoPeakRatio x paper white; paper white 200) apply, and HdrPaperWhite / HdrPeak set them.

#include "display_info.h"
#include "log.h"

#include <atomic>

Rhi::DisplayHdrInfo Rhi::QueryWindowDisplay(void* window)
{
    (void)window;
    static std::atomic<bool> logged{false};
    if (!logged.exchange(true))
        LOG_GPU(INFO, "Display HDR query: no OS query here; HDR10 is used if the compositor offers it to the window's surface");
    DisplayHdrInfo info;
    info.found = true;
    info.hdr_mode = true; // decided by the surface's formats (above)
    info.name = "the compositor's";
    return info;
}

uint64_t Rhi::WindowDisplayKey(void* window)
{
    (void)window;
    return 0; // VERIFIED_NOOP: no display query here (QueryWindowDisplay above), so nothing to re-check
}

float Rhi::SdrWhiteLevelNits(const wchar_t* gdi_name)
{
    (void)gdi_name;
    return 0.0f; // VERIFIED_NOOP: no OS SDR brightness setting outside Windows; callers treat 0 as unknown
}
