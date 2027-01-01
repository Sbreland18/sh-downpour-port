#pragma once
// A window with a device of the port's graphics layer behind it

#include "rhi.h"

#include <SDL3/SDL.h>
#ifndef _WIN32
#include <SDL3/SDL_vulkan.h>
#endif

#include <memory>

struct WindowDevice
{
    SDL_Window* window = nullptr;
    std::unique_ptr<Rhi::Device> device;

    WindowDevice(Rhi::Backend backend, const char* title, int width, int height, SDL_WindowFlags flags, bool validation)
    {
        if (!SDL_Init(SDL_INIT_VIDEO))
            return;
#ifndef _WIN32
        flags |= SDL_WINDOW_VULKAN;
#endif
        window = SDL_CreateWindow(title, width, height, flags);
        if (!window)
            return;
        SDL_GetWindowSizeInPixels(window, &width, &height);
        Rhi::DeviceDesc desc;
        desc.width = uint32_t(width), desc.height = uint32_t(height), desc.validation = validation, desc.streamline = false;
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
    ~WindowDevice()
    {
        device.reset();
        if (window)
            SDL_DestroyWindow(window);
        SDL_Quit();
    }
    WindowDevice(const WindowDevice&) = delete;
    WindowDevice& operator=(const WindowDevice&) = delete;
};
