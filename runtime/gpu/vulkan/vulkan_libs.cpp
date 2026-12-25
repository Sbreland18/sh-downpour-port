// The implementations of volk and Vulkan Memory Allocator (runtime/thirdparty/vulkan, fetched by
// tools/fetch_sdks.py; docs/third-party-licenses.md), compiled once for the Vulkan backend.
// Third-party code: its warnings are not ours.

#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Weverything"
#endif

#define VOLK_IMPLEMENTATION
#define VMA_IMPLEMENTATION
#include "vulkan_common.h"

#if defined(__clang__)
#pragma clang diagnostic pop
#endif
