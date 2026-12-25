#pragma once
// What XeSS asks of the Vulkan instance and device (vulkan_upscaler_xess.cpp), asked before they
// are made: the backend enables what is there and tells XessSetEnabled whether all of it was.
// Each returns false (nothing asked) without libxess.dll or the SDK.

#include "vulkan_common.h"

#include <vector>

namespace Rhi::Vulkan
{
    bool XessInstanceExtensions(std::vector<const char*>& extensions, uint32_t& min_api);
    bool XessDeviceExtensions(VkInstance instance, VkPhysicalDevice adapter, std::vector<const char*>& extensions);
    // Patches the feature chain that starts at *chain (a VkPhysicalDeviceFeatures2), adding
    // structures where needed (owned by XeSS).
    bool XessDeviceFeatures(VkInstance instance, VkPhysicalDevice adapter, void** chain);
    void XessSetEnabled(bool enabled);
    bool XessEnabled();
}
