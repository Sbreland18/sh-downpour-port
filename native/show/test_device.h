#pragma once
// A device of the port's graphics layer behind a window that nobody sees, for tests

#include "rhi.h"

#include <SDL3/SDL.h>
#ifndef _WIN32
#include <SDL3/SDL_vulkan.h>
#endif

#include <memory>

struct TestDevice
{
    SDL_Window* window = nullptr;
    std::unique_ptr<Rhi::Device> device;

    explicit TestDevice(Rhi::Backend backend)
    {
        if (!SDL_Init(SDL_INIT_VIDEO))
            return;
#ifdef _WIN32
        constexpr SDL_WindowFlags kFlags = SDL_WINDOW_HIDDEN;
#else
        constexpr SDL_WindowFlags kFlags = SDL_WINDOW_HIDDEN | SDL_WINDOW_VULKAN;
#endif
        window = SDL_CreateWindow("Silent Hill: Downpour (test)", 320, 180, kFlags);
        if (!window)
            return;
        Rhi::DeviceDesc desc;
        desc.width = 320, desc.height = 180, desc.validation = true, desc.streamline = false;
#ifdef _WIN32
        desc.window.hwnd = SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
#else
        desc.window.handle = window;
        desc.window.vulkan_instance_extensions = [](uint32_t* count) -> const char* const* {
            Uint32 n = 0;
            const char* const* const names = SDL_Vulkan_GetInstanceExtensions(&n);
            *count = names ? n : 0;
            return names;
        };
        desc.window.create_vulkan_surface = [](void* of, void* instance, uint64_t* surface) -> bool {
            VkSurfaceKHR made{};
            if (!SDL_Vulkan_CreateSurface(static_cast<SDL_Window*>(of), static_cast<VkInstance>(instance), nullptr, &made))
                return false;
            *surface = reinterpret_cast<uint64_t>(made);
            return true;
        };
#endif
        device = Rhi::CreateDevice(backend, desc);
    }
    ~TestDevice()
    {
        device.reset();
        if (window)
            SDL_DestroyWindow(window);
        SDL_Quit();
    }
    TestDevice(const TestDevice&) = delete;
    TestDevice& operator=(const TestDevice&) = delete;
};
